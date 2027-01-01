#include "Host/HostClient.h"

#include "Feature.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/ProfilingRenderer.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Plugin.h"
#include "Render/FrameDispatcher.h"
#include "Settings/FeatureConfig.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "World/SceneResolver.h"

#include "PerformanceOverlay.h"
#include "RenderDoc.h"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>

#include <d3d11.h>

namespace cs::host
{
	namespace
	{
		constexpr std::uint32_t kBindingPollFrames = 120;
		constexpr float kStartupNoticeSeconds = 10.0f;
		constexpr const char* kUnavailableStatus = "Community Shaders menu unavailable. Restart and check FO4CommunityShaders.log.";

		auto* L = cs::log::Get("cs.host");

		bool Check(std::string_view a_operation, dmui::Result a_result)
		{
			if (!a_result)
				L->warn("DearModdingUI {} failed: {}", a_operation, a_result.Name());
			return bool(a_result);
		}

		// Logs a failure once, until the call succeeds or fails another way.
		bool CheckOnce(std::string_view a_operation, dmui::Result a_result, log::ChangeLatch<DMUI_Result>& a_failure)
		{
			if (a_result)
				a_failure.Reset();
			else if (a_failure.Update(a_result.code))
				L->warn("DearModdingUI {} failed: {}", a_operation, a_result.Name());
			return bool(a_result);
		}

		FeaturePageInput DescribeFeature(Feature& a_feature)
		{
			return {
				.name = std::string(a_feature.GetName()),
				.displayName = std::string(a_feature.GetDisplayName()),
				.category = a_feature.GetCategory(),
				.summary = a_feature.GetFeatureSummary(),
				.active = a_feature.IsActive(),
				.inFeatureList = a_feature.IsInFeatureList()
			};
		}

		// Widgets edit the draft; a stale one would post old values back.
		template <class Draw>
		void DrawEditing(Feature& a_feature, Draw&& a_draw)
		{
			if (auto* live = a_feature.GetLiveSettings())
				live->BeginDraft();
			a_draw();
			FeatureManager::Get().CommitEdits(a_feature, false);
		}

		bool IsComparing(const Feature& a_feature)
		{
			return settings::liveComparisonActive && a_feature.SharesLiveSettings();
		}

		// Controls outside the feature's own settings page.
		template <class Draw>
		void DrawHostedControls(Feature& a_feature, Draw&& a_draw)
		{
			const auto restartSettings = a_feature.RestartPending();
			const ui::FieldPage page{ a_feature.GetName(), restartSettings };
			DrawEditing(a_feature, [&] {
				const ui::Disabled disabled{ IsComparing(a_feature) };
				a_draw();
			});
		}

		// Names the scene parts whose values replace the player's right now.
		void DrawSceneOverrideNote(Feature& a_feature)
		{
			const auto* live = a_feature.GetLiveSettings();
			if (!live || !a_feature.IsActive() || !live->overrides.HasEnabled())
				return;
			std::map<scene::Decider, std::size_t> counts;
			for (const auto& decider : scene::GetResolved(*live).deciders | std::views::values)
				++counts[decider];
			if (counts.empty()) {
				ui::Text("Scene overrides in the CS Editor change this feature, but none apply here right now.", { .tone = ui::Tone::kDisabled, .wrap = true });
				return;
			}
			ui::DrawActionField({ "scene-overrides", { .label = "Overridden here by", .help = "These replace settings on this page while they apply. Change them in the CS Editor." } }, [&] {
				for (const auto& [decider, count] : counts)
					ui::Text(std::format("{} ({} setting{})", scene::DescribeEntry(decider.layer, decider.entry), count, count == 1 ? "" : "s"), { .tone = ui::Tone::kInfo, .wrap = true });
			});
		}

		// The Enabled switch and the frame cost, whichever the feature has.
		void DrawEnabledRow(Feature& a_feature)
		{
			const std::string name{ a_feature.GetName() };
			const bool cost = ProfilingRenderer::HasFeatureCost(name);
			if (!a_feature.SupportsEnableToggle()) {
				if (cost)
					ui::DrawActionField({ "feature-cost", { .label = "Frame cost" } }, [&] { ProfilingRenderer::RenderFeatureCost(name); });
				return;
			}
			bool enabled = a_feature.IsSwitchedOn();
			const auto state = a_feature.GetSwitchState();
			if (!state.Editable()) {
				const char* reason = state.suspended                         ? "Custom shaders are off for a required pass." :
				                     state.mode != FeatureSwitch::Mode::User ? "The scene preset controls this feature." :
				                                                               "Loaded for presets only. Enable this feature at startup and restart for manual control.";
				ui::Text(std::format("Currently {}. {} Your setting is {}.", state.Effective(enabled) ? "on" : "off",
							 reason, enabled ? "on" : "off"),
					{ .wrap = true });
				if (cost)
					ui::DrawActionField({ "feature-cost", { .label = "Frame cost" } }, [&] { ProfilingRenderer::RenderFeatureCost(name); });
				return;
			}
			const auto edit = ui::DrawField(
				{ "enabled", { .label = "Enabled" } }, enabled != a_feature.BaseEnabled(),
				[&]() -> ui::Edit {
					const ui::Layout row{ "row", { ui::Fit(), ui::Fit() } };
					if (!row)
						return {};
					row.Next();
					const auto toggled = ui::Toggle("value", enabled);
					row.Next();
					if (cost)
						ProfilingRenderer::RenderFeatureCost(name);
					return toggled;
				},
				[&] { enabled = a_feature.BaseEnabled(); });
			if (edit.changed)
				HostClient::PostSwitch(a_feature, "enabled", enabled);
		}

		void DrawDebugOverrides(std::span<FeatureDebugOverride> a_overrides)
		{
			for (auto& value : a_overrides) {
				const std::string id(value.id);
				bool enabled = value.Get().has_value();
				if (ui::EditSetting({ id + "-override", { .label = std::format("Enable {} Override", value.label) } }, enabled, false).changed)
					value.Set(enabled ? std::optional{ 1.0f } : std::nullopt);
				if (!enabled)
					continue;
				float amount = value.Get().value_or(1.0f);
				if (ui::EditSetting({ id, { .label = value.label, .format = "%.2f" } }, amount, 1.0f, { 0.0f, value.maximum }).changed)
					value.Set(amount);
			}
		}

		// One collapsed Debug section: views, overrides, tooling, then profiling.
		void DrawFeatureDebugSection(Feature& a_feature)
		{
			const std::string name{ a_feature.GetName() };
			const bool views = !a_feature.GetDebugViews().empty();
			const auto overrides = a_feature.GetDebugOverrides();
			const bool tooling = a_feature.HasDebugUI();
			const bool timers = ProfilingRenderer::HasFeatureTimers(name);
			if (!views && overrides.empty() && !tooling && !timers)
				return;
			const auto id = std::format("feature-debug-{}", name);
			const ui::Section section{ id, { .title = "Debug", .count = static_cast<std::uint32_t>(views + !overrides.empty() + tooling + timers), .collapsible = true, .collapsed = true } };
			if (!section)
				return;
			if (views)
				Menu::Get().DrawDebugViewSelector(a_feature);
			DrawDebugOverrides(overrides);
			if (tooling) {
				CS_FEATURE_ZONE(&a_feature, "DrawDebug");
				a_feature.DrawDebug();
			}
			if (timers)
				ProfilingRenderer::RenderFeatureTimers(name);
		}
	}

	HostClient::HostClient() :
		_client({
			.id = "dearmodding.community-shaders",
			.name = "Community Shaders",
			.version = { Plugin::VERSION[0], Plugin::VERSION[1] },
			.icon = kClientIconName.data(),
			.onReady = [this] {
				L->info("DearModdingUI is ready; hosted pages, overlays, and hotkeys are active");
				PostStartupNotices(); },
			.onUnavailable = [](DMUI_UnavailableReason a_reason) { L->warn("DearModdingUI became unavailable (reason={}); Community Shaders UI is disabled for this session", a_reason); },
		})
	{}

	HostClient& HostClient::Get()
	{
		static HostClient instance;
		return instance;
	}

	void HostClient::PostSwitch(Feature& a_feature, std::string_view a_key, bool a_on)
	{
		render::PostToFrame([&a_feature, a_key, a_on] {
			// Preset control may have changed since the widget was drawn.
			if (a_key == "enabled" && !a_feature.GetSwitchState().Editable())
				return;
			std::string error;
			if (!FeatureManager::Get().CommitLiveSettings(
					a_feature, toml::table{ { a_key, a_on } }, settings::Scope::kImmediate,
					settings::Persist::kNow, "DearModdingUI::PostSwitch", error))
				L->warn("{} {} switch failed: {}", a_feature.GetName(), a_key, error);
		});
	}

	void HostClient::StepHistory(bool a_undo)
	{
		render::PostToFrame([a_undo] {
			auto& history = FeatureManager::Get().History();
			const auto stepped = a_undo ? history.Undo() : history.Redo();
			if (!stepped)
				Menu::ShowToast(stepped.error(), 6.0f, dmui::Severity::kError);
			else if (*stepped)
				Menu::ShowToast(std::format("{}: {}", a_undo ? "Undid" : "Redid", **stepped), 2.5f);
			else
				Menu::ShowToast(a_undo ? "Nothing to undo" : "Nothing to redo", 2.5f);
		});
	}

	void HostClient::DiscoverAndRegister() noexcept
	{
		try {
			_registrationComplete.store(false, std::memory_order_release);
			if (const auto connected = _client.Connect(); !connected) {
				if (connected == DMUI_RESULT_HOST_NOT_INITIALIZED)
					L->info("DearModdingUI host not found; Community Shaders is running headless (no menu, overlay, or diagnostic hotkeys)");
				else
					L->warn("DearModdingUI connection rejected: {}; Community Shaders is running headless (no menu, overlay, or diagnostic hotkeys)", connected.Name());
				return;
			}
			if (!RegisterPages() || !RegisterObservers()) {
				static_cast<void>(_client.SetStatus(dmui::Severity::kError, kUnavailableStatus));
				L->error("DearModdingUI registration was only partially accepted; registered callbacks remain disabled");
				return;
			}
			RegisterActions();
			_registrationComplete.store(true, std::memory_order_release);
			PublishInitialStatus();
			L->info(
				"Registered {} forwarding-only pages with DearModdingUI",
				_pages.size());
		} catch (...) {
			L->error(
				"DearModdingUI registration failed: {}; registered callbacks remain disabled",
				util::CurrentExceptionMessage());
		}
	}

	std::unique_ptr<const HostClient::SearchFields> HostClient::DescribeSettings(const Feature& a_feature)
	{
		auto fields = std::make_unique<SearchFields>();
		for (const auto& setting : a_feature.GetSettingsSchema()) {
			if (setting.retired || setting.description.empty())
				continue;
			fields->Add(dmui::Bool<SearchState>{ ui::FieldId(a_feature.GetName(), setting.key),
				dmui::Bind<SearchState>([](const SearchState&) { return false; }, [](SearchState&, const bool&) {}, false),
				{ .label = setting.description, .help = setting.help, .noDefault = true } });
		}
		return fields;
	}

	bool HostClient::RegisterPages()
	{
		std::vector<FeaturePageInput> inputs;
		std::vector<Feature*> features;
		std::vector<const FeatureWindow*> windows;
		for (auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
			if (!feature || !feature->IsInMenu())
				continue;
			if (const auto* window = feature->GetWindow()) {
				_windows.push_back({ feature, window });
				windows.push_back(window);
			}
			inputs.push_back(DescribeFeature(*feature));
			features.push_back(feature);
		}

		auto catalog = BuildPageCatalog(inputs, windows);
		for (const auto& category : catalog.categories) {
			if (!Check("register category", _client.AddCategory({ .id = category.id,
												.name = category.displayName,
												.icon = category.iconName,
												.sortKey = category.sortKey })))
				return false;
		}

		_pages.reserve(catalog.pages.size());
		for (auto descriptor : catalog.pages) {
			auto page = std::make_unique<Page>();
			page->feature = descriptor.kind == HostPageKind::kFeature ?
			                    features[descriptor.featureIndex] :
			                descriptor.kind == HostPageKind::kProfiling ?
			                    features::PerformanceOverlay::GetSingleton() :
			                    nullptr;
			page->descriptor = std::move(descriptor);
			_pages.push_back(std::move(page));
			auto* stored = _pages.back().get();
			const auto& entry = stored->descriptor;
			const dmui::PageInfo info{
				.id = entry.id,
				.name = entry.displayName,
				.category = entry.categoryId,
				.summary = entry.summary,
				.sortKey = entry.sortKey
			};
			const auto draw = [this, stored] {
				if (_registrationComplete.load(std::memory_order_acquire))
					DrawPage(*stored);
			};
			if (IsManagedOverlay(entry.kind)) {
				stored->handle = _client.AddOverlay(info, draw);
			} else if (stored->feature) {
				stored->searchFields = DescribeSettings(*stored->feature);
				stored->handle = _client.AddPage(info, draw, *stored->searchFields);
			} else {
				stored->handle = _client.AddPage(info, draw);
			}
			if (!stored->handle) {
				L->warn("DearModdingUI rejected page '{}'", entry.id);
				return false;
			}
			if (stored->descriptor.kind == HostPageKind::kFeatureWindow)
				_windows[stored->descriptor.featureIndex].overlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kShaderCompileOverlay)
				_shaderCompileOverlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kFeatureStatusOverlay)
				_featureStatusOverlay.page = stored;
		}
		return true;
	}

	bool HostClient::RegisterObservers()
	{
		return Check("register frame observer", _client.AddFrameObserver([this] {
			if (_registrationComplete.load(std::memory_order_acquire))
				ObserveFrame();
		})) && Check("register page activity observer", _client.AddPageActivityObserver([this](const dmui::PageActivity& a_activity) {
			if (_registrationComplete.load(std::memory_order_acquire))
				ObservePageActivity(a_activity);
		}));
	}

	void HostClient::RegisterAction(dmui::ActionInfo a_info, ActionPress a_press, std::function<bool()> a_enabled)
	{
		const auto run = [this, press = std::move(a_press)](const dmui::ActionEvent& a_event) {
			if (a_event.pressed && _registrationComplete.load(std::memory_order_acquire))
				press(a_event);
		};
		auto action = _client.AddAction(a_info, run);
		// The host owns the chord grammar; keep the action listed for user binding.
		if (!action && !a_info.chord.empty()) {
			L->warn("DearModdingUI rejected action '{}' with key '{}'; registering it unbound", a_info.name.c_str(), a_info.chord.c_str());
			a_info.chord = dmui::kUnbound;
			action = _client.AddAction(a_info, run);
		}
		if (!action) {
			L->warn("DearModdingUI rejected action '{}'", a_info.name.c_str());
			return;
		}
		auto& channel = _actions.emplace_back(a_info.id.c_str(), a_info.name.c_str(), action);
		channel.enabled = std::move(a_enabled);
		channel.bindable = !a_info.chord.empty();
		SetEnabled(channel);
	}

	void HostClient::RegisterActions()
	{
		using enum dmui::ActionContext;
		const auto add = [this](Feature& a_feature, const FeatureHotkey& a_hotkey) {
			RegisterAction({ .id = a_hotkey.id, .name = a_hotkey.name, .chord = a_hotkey.chord, .context = a_hotkey.context }, [&a_feature, &a_hotkey](const auto&) {
				if (a_feature.IsHealthy())
					a_hotkey.press(); }, [&a_feature] { return a_feature.IsHealthy(); });
		};
		for (const auto& channel : _windows)
			add(*channel.feature, channel.window->hotkey);
		for (auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
			for (const auto& hotkey : feature->GetHotkeys())
				add(*feature, hotkey);
		}

		RegisterAction({ .id = "dearmodding.cs.shaders.clear-cache", .name = "Clear Shader Cache", .icon = "trash", .titleBar = true }, [](const auto&) { Menu::Get().RequestClearShaderCache(); });
		RegisterAction({ .id = "dearmodding.cs.shaders.toggle", .name = "Toggle Custom Shaders", .chord = "NumpadMultiply", .context = kHostInputInactive }, [](const auto&) { Menu::ToggleCustomShaders(); }, [] { return !settings::liveComparisonActive.load(std::memory_order_acquire); });

		const auto addStep = [this](const char* a_id, const char* a_name, const char* a_icon, const char* a_tooltip, const char* a_chord, bool a_undo) {
			// An enabled key is kept from the game, so it needs the menu or an editor open.
			RegisterAction({ .id = a_id, .name = a_name, .icon = a_icon, .tooltip = a_tooltip, .chord = a_chord }, [this, a_undo](const dmui::ActionEvent& a_event) {
				if (!a_event.fromKey || _pageShown)
					StepHistory(a_undo); }, [this] { return _menuOpen || _pageShown; });
		};
		addStep("dearmodding.cs.settings.undo", "Undo Setting Change", "arrow-u-up-left", "Undo the last change to a feature's settings", "Ctrl+Z", true);
		addStep("dearmodding.cs.settings.redo", "Redo Setting Change", "arrow-u-up-right", "Redo the change you undid", "Ctrl+Y", false);
		addStep("dearmodding.cs.settings.redo-alternate", "Redo Setting Change (alternate)", "arrow-u-up-right", "Redo the change you undid", "Ctrl+Shift+Z", false);

		auto* renderDoc = features::RenderDoc::GetSingleton();
		const auto capturing = [renderDoc] { return renderDoc->IsHealthy() && renderDoc->CaptureHotkeysEnabled(); };
		const auto addCapture = [&](const char* a_id, const char* a_name, const std::string& a_chord, void (features::RenderDoc::*a_capture)()) {
			RegisterAction({ .id = a_id, .name = a_name, .chord = a_chord, .context = kHostInputInactive }, [renderDoc, capturing, a_capture](const auto&) {
				if (capturing())
					(renderDoc->*a_capture)(); }, capturing);
		};
		// Multi-frame capture wins conflicting defaults by registering first.
		addCapture("dearmodding.cs.renderdoc.multi-capture", "Capture Configured Frames (alternate)", renderDoc->SuggestedMultiCaptureHotkey(), &features::RenderDoc::TriggerMultiFrameCapture);
		addCapture("dearmodding.cs.renderdoc.capture", "Capture Configured Frames", renderDoc->SuggestedCaptureHotkey(), &features::RenderDoc::TriggerCapture);
		if (renderDoc->SuggestedCaptureHotkey() == renderDoc->SuggestedMultiCaptureHotkey())
			L->warn("RenderDoc capture hotkeys both suggest '{}'; multi-frame capture takes precedence unless the host override changes either binding", renderDoc->SuggestedMultiCaptureHotkey());

		RegisterAction({ .id = "dearmodding.cs.logging.dump", .name = "Dump Community Shaders Log", .chord = log::GetDumpHotkey() }, [](const auto&) { telemetry::pump::RequestDump(); });

		// Last, so a player's own Page Up or Page Down binding wins.
		const auto blocking = [] { return Menu::blocksShaders.load(std::memory_order_relaxed); };
		RegisterAction({ .id = "dearmodding.cs.shaders.block-previous", .name = "Block Previous Shader", .chord = "PageUp" }, [](const auto&) { Menu::StepBlockedShader(false); }, blocking);
		RegisterAction({ .id = "dearmodding.cs.shaders.block-next", .name = "Block Next Shader", .chord = "PageDown" }, [](const auto&) { Menu::StepBlockedShader(true); }, blocking);
	}

	void HostClient::PublishInitialStatus() noexcept
	{
		std::size_t active{};
		std::size_t failed{};
		for (const auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
			if (!feature)
				continue;
			active += feature->IsActive() ? 1u : 0u;
			if (feature->GetState().runtimeState != FeatureRuntimeState::kFailed)
				continue;
			++failed;
			const auto scope = std::string(feature->GetName());
			const auto detail = feature->GetState().detail.empty() ?
			                        std::string("Feature initialization failed.") :
			                        feature->GetState().detail;
			Check("report feature diagnostic", _client.ReportDiagnostic({ .summary = "Feature unavailable", .detail = detail, .scope = scope, .severity = dmui::Severity::kError }));
		}

		const auto status = failed ?
		                        std::format(
									"{} feature{} active; {} failed. See diagnostics.",
									active,
									active == 1 ? "" : "s",
									failed) :
		                        std::format(
									"{} feature{} active.",
									active,
									active == 1 ? "" : "s");
		Check("publish client status", _client.SetStatus(failed ? dmui::Severity::kWarning : dmui::Severity::kInfo, status));
	}

	void HostClient::DrawPage(Page& a_page)
	{
		if (!IsManagedOverlay(a_page.descriptor.kind)) {
			_pageDrawn = true;
			_menuPage = &a_page;
		}
		switch (a_page.descriptor.kind) {
		case HostPageKind::kHome:
			Menu::Get().DrawHome();
			break;
		case HostPageKind::kAdvanced:
			Menu::Get().DrawAdvanced();
			break;
		case HostPageKind::kProfiling:
			DrawProfilingPage(a_page.feature);
			break;
		case HostPageKind::kPresets:
			Menu::Get().DrawPresets();
			break;
		case HostPageKind::kChangelog:
			Menu::Get().DrawChangelog();
			break;
		case HostPageKind::kFeature:
			if (a_page.feature)
				DrawFeaturePage(*a_page.feature);
			break;
		case HostPageKind::kFeatureWindow:
			DrawWindow(_windows[a_page.descriptor.featureIndex]);
			break;
		case HostPageKind::kShaderCompileOverlay:
			DrawShaderCompileOverlayPage();
			break;
		case HostPageKind::kFeatureStatusOverlay:
			DrawFeatureStatusOverlayPage();
			break;
		}
	}

	// Pass timings, then the Performance Overlay feature page.
	void HostClient::DrawProfilingPage(Feature* a_overlay)
	{
		if (const ui::Section section{ "profiling-timings", { .title = "Pass Timings", .collapsible = true } }; section)
			ProfilingRenderer::RenderStatistics();
		if (!a_overlay)
			return;
		if (const ui::Section section{ "profiling-overlay", { .title = "Performance Overlay", .collapsible = true } }; section)
			DrawFeaturePage(*a_overlay);
	}

	void HostClient::DrawFeaturePage(Feature& a_feature)
	{
		// A failure quarantines the feature and posts a diagnostic first.
		const auto guard = [this, &a_feature](std::string_view a_phase, const char* a_summary, auto&& a_fn) -> decltype(auto) {
			return FeatureManager::Get().QuarantineOnThrow(a_feature, a_phase, a_fn, [&](const std::string& a_reason) {
				Check("report feature callback diagnostic", _client.ReportDiagnostic({ .summary = a_summary, .detail = a_reason, .scope = a_feature.GetName().data(), .severity = dmui::Severity::kError }));
			});
		};

		// Enabled toggle, settings and Debug section, saved once an edit completes.
		const auto drawControls = [&]() -> bool {
			if (!FeatureManager::Get().PrepareMenuCallback(
					a_feature, "DearModdingUI::DrawSettings"))
				return false;
			CS_FEATURE_ZONE(&a_feature, "DrawSettings");
			const bool comparing = IsComparing(a_feature);
			static constexpr auto failed = "Feature settings callback failed";
			DrawEditing(a_feature, [&] {
				const ui::Disabled disabled{ comparing };
				guard("DearModdingUI::DrawSettings", failed, [&] {
					DrawEnabledRow(a_feature);
					a_feature.DrawSettings();
				});
				guard("DearModdingUI::DrawDebug", failed, [&] { DrawFeatureDebugSection(a_feature); });
			});
			return true;
		};

		const auto& state = a_feature.GetState();
		const bool failed = state.runtimeState == FeatureRuntimeState::kFailed;
		const bool faulted = failed || state.runtimeState == FeatureRuntimeState::kDegraded;
		if (faulted)
			ui::DrawTextField({ "feature-failure", { .label = failed ? "Error" : "Warning" } },
				state.detail.empty() ? "See the log for details." : state.detail, failed ? ui::Tone::kError : ui::Tone::kWarning);
		else if (state.runtimeState == FeatureRuntimeState::kActive && !state.detail.empty())
			ui::DrawTextField({ "feature-note", { .label = "Status" } }, state.detail);
		else if (!a_feature.IsActive() && !state.detail.empty())
			ui::DrawTextField({ "inactive-feature", { .label = "Availability" } }, state.detail, ui::Tone::kWarning);
		else if (!a_feature.IsActive() && a_feature.IsInstalled() && feature_config::LoadsAtStartup(a_feature.GetConfigKey()))
			ui::DrawTextField({ "inactive-feature", { .label = "Availability" } }, "This feature will be available after restart.", ui::Tone::kWarning);
		else if (!a_feature.IsActive() && a_feature.IsInstalled())
			ui::DrawTextField({ "inactive-feature", { .label = "Availability" } }, "Not loaded. Turn it on in Advanced, then restart.", ui::Tone::kDisabled);

		DrawSceneOverrideNote(a_feature);

		const auto restartSettings = a_feature.RestartPending();
		const ui::FieldPage page{ a_feature.GetName(), restartSettings };
		if (faulted) {
			guard("DearModdingUI::DrawFailLoadMessage", "Feature failure UI callback failed", [&] {
				DrawEditing(a_feature, [&] { a_feature.DrawFailLoadMessage(); });
			});
		}
		if (!a_feature.IsActive())
			return;
		if (!drawControls())
			return;
		struct ResetState
		{
			bool resettable{};
			bool modified{};
		};
		const auto resetState = guard("DearModdingUI::SettingsRowMetadata", "Feature reset metadata callback failed", [&] {
			const bool resettable = a_feature.HasResettableSettings();
			return ResetState{ resettable, resettable && a_feature.HasModifiedSettings() };
		});
		if (!resetState.resettable)
			return;
		const auto comparing = IsComparing(a_feature);
		const ui::Disabled disabled{ comparing || !resetState.modified };
		if (ui::DrawButtonField({ "feature-reset", { .label = "Restore defaults", .help = "Puts every setting on this page back to its default, or to your preset's value." } }, "Restore")) {
			render::PostToFrame([&a_feature, guard] {
				guard("DearModdingUI::RestoreDefaultSettings", "Feature reset callback failed", [&] {
					std::string error;
					if (!FeatureManager::Get().RestoreDefaults(a_feature, error))
						L->warn("{} restore defaults failed: {}", a_feature.GetName(), error);
				});
			});
		}
	}

	void HostClient::DrawFeatureEditor(Feature& a_feature, const std::optional<WorldView>& a_view, ui::EditSession& a_edits)
	{
		if (auto* previous = std::exchange(_editorFeature, &a_feature); previous && previous != &a_feature)
			FlushEdits(*previous);
		FeatureManager::Get().RunRuntimeCallback(a_feature, "DearModdingUI::DrawEditor", [&] {
			DrawHostedControls(a_feature, [&] { a_feature.DrawEditor(a_view, a_edits); });
		});
	}

	void HostClient::DrawWindow(const WindowChannel& a_channel)
	{
		auto& feature = *a_channel.feature;
		const auto& window = *a_channel.window;
		if (!window.wantsInput) {
			DrawFeatureOverlay(feature, window.draw);
			return;
		}
		_pageDrawn |= a_channel.focused;
		DrawFeatureOverlay(feature, [&] { DrawHostedControls(feature, window.draw); });
	}

	void HostClient::OpenWindow(const Feature& a_feature)
	{
		const auto channel = std::ranges::find(_windows, &a_feature, &WindowChannel::feature);
		if (channel == _windows.end() || !channel->window->open || !channel->window->canOpen())
			return;
		if (_menuOpen) {
			if (const auto closed = _client.CloseMenu(); !closed) {
				Menu::ShowToast(closed == DMUI_RESULT_UNSUPPORTED_ABI ? "This needs DearModdingUI 0.3.1 or newer." : "Close the menu first.",
					6.0f, dmui::Severity::kWarning, channel->window->title);
				return;
			}
			_menuOpen = false;
			channel->returnTo = _menuPage;
		}
		channel->window->open();
		SyncWindows();
	}

	void HostClient::SelectPage(const Feature& a_feature) noexcept
	{
		if (const auto page = std::ranges::find(_pages, &a_feature, &Page::feature); page != _pages.end())
			Check("select page", _client.SelectPage((*page)->handle));
	}

	void HostClient::SelectPage(HostPageKind a_kind) noexcept
	{
		if (const auto page = std::ranges::find(_pages, a_kind, [](const auto& a_page) { return a_page->descriptor.kind; }); page != _pages.end())
			Check("select page", _client.SelectPage((*page)->handle));
	}

	std::string HostClient::HotkeyChord(const FeatureHotkey& a_hotkey) const
	{
		const auto action = std::ranges::find(_actions, std::string_view(a_hotkey.id), &ActionChannel::id);
		return action == _actions.end() ? a_hotkey.chord : std::string(_client.ActionBinding(action->action).chord);
	}

	void HostClient::DrawShaderCompileOverlayPage()
	{
		_shaderCompile.Draw();
	}

	void HostClient::DrawFeatureStatusOverlayPage()
	{
		for (auto* feature : FeatureManager::Get().GetAll()) {
			if (ShowsStatusOverlay(*feature))
				DrawFeatureOverlay(*feature, [feature] { feature->DrawOverlay(); });
		}
	}

	void HostClient::DrawFeatureOverlay(Feature& a_feature, const std::function<void()>& a_draw)
	{
		auto& manager = FeatureManager::Get();
		if (manager.PrepareRuntimeCallback(a_feature, "DearModdingUI::DrawOverlay"))
			manager.QuarantineOnThrow(a_feature, "DearModdingUI::DrawOverlay", a_draw);
	}

	bool HostClient::ShowsStatusOverlay(const Feature& a_feature) noexcept
	{
		return a_feature.IsHealthy() && a_feature.IsOverlayActive();
	}

	void HostClient::ObserveFrame() noexcept
	{
		try {
			_menuOpen = _client.State().menuVisible != 0;
			_pageShown = std::exchange(_pageDrawn, false);
			Menu::Get().ObserveHostFrame();

			auto* performance = features::PerformanceOverlay::GetSingleton();
			FeatureManager::Get().RunRuntimeCallback(*performance, "DearModdingUI::TickHostFrame", [&] { performance->TickHostFrame(); });
			for (auto& channel : _actions)
				SetEnabled(channel);
			// Bindings change only through host UI and are only logged.
			if (_bindingPollCountdown == 0) {
				_bindingPollCountdown = kBindingPollFrames;
				for (auto& channel : _actions)
					ObserveBinding(channel);
			} else {
				--_bindingPollCountdown;
			}
			SyncWindows();
			SyncShaderCompileOverlay();
			SyncFeatureStatusOverlay();
		} catch (...) {
			L->error("DearModdingUI frame observer failed");
		}
	}

	void HostClient::PostStartupNotices() noexcept
	{
		if (const auto reset = feature_config::ResetValueCount())
			PostNotification(dmui::Severity::kWarning,
				std::format("{} setting{} reset to defaults; see the log.", reset, reset == 1 ? " was" : "s were"),
				kStartupNoticeSeconds);
		auto& features = FeatureManager::Get();
		for (auto* feature : features.GetAll()) {
			features.RunRuntimeCallback(*feature, "DearModdingUI::StartupNotice", [&] {
				if (auto notice = feature->GetStartupNotice(); !notice.empty())
					PostNotification(dmui::Severity::kWarning, std::move(notice),
						kStartupNoticeSeconds, std::string(feature->GetDisplayName()));
			});
		}
	}

	void HostClient::FlushEdits(Feature& a_feature) noexcept
	{
		auto& manager = FeatureManager::Get();
		constexpr std::string_view phase = "DearModdingUI::SaveSettings";
		// Inactive features draw editable settings, so they must also flush.
		if (!manager.PrepareMenuCallback(a_feature, phase))
			return;
		try {
			manager.CommitEdits(a_feature, true);
		} catch (...) {
			manager.QuarantineRuntimeCallback(a_feature, phase, util::CurrentExceptionMessage());
		}
	}

	void HostClient::FlushPage(Feature* a_owner) noexcept
	{
		if (auto* editor = std::exchange(_editorFeature, nullptr))
			FlushEdits(*editor);
		if (a_owner)
			FlushEdits(*a_owner);
	}

	void HostClient::ObservePageActivity(
		const dmui::PageActivity& a_activity) noexcept
	{
		if (a_activity.kind != dmui::PageActivityKind::kDeactivated &&
			a_activity.kind != dmui::PageActivityKind::kChanged)
			return;
		Menu::Get().ReleaseImages();
		const auto closed = std::ranges::find(_pages, a_activity.previous, &Page::handle);
		FlushPage(closed != _pages.end() ? (*closed)->feature : nullptr);
	}

	void HostClient::SyncWindows() noexcept
	{
		for (auto& channel : _windows) {
			const auto& window = *channel.window;
			// Opening the menu closes an editor window for good.
			if (window.wantsInput && _menuOpen && window.shown()) {
				channel.returnTo = nullptr;
				window.close();
			}
			const bool shown = channel.feature->IsHealthy() && window.shown();
			SyncOverlay(channel.overlay, window.title.c_str(), shown, window.options());
			if (!window.wantsInput || !channel.overlay.page)
				continue;
			if (std::exchange(channel.shown, shown) && !shown)
				FlushPage(channel.feature);
			if (channel.returnTo && !window.shown()) {
				const auto* page = std::exchange(channel.returnTo, nullptr);
				if (!_menuOpen && window.canOpen())
					Check("return to the menu", _client.SelectPage(page->handle));
			}
			SyncWindowInput(channel);
		}
	}

	void HostClient::SyncWindowInput(WindowChannel& a_channel) noexcept
	{
		const auto page = a_channel.overlay.page->handle;
		const auto& window = *a_channel.window;
		const auto info = _client.OverlayInfo(page);
		const bool focused = info.focused != 0;
		if (std::exchange(a_channel.focused, focused) && !focused && info.focusEndReason != DMUI_OVERLAY_FOCUS_END_RELEASED) {
			// Only the player's own close goes back to the menu.
			if (info.focusEndReason != DMUI_OVERLAY_FOCUS_END_CANCELED)
				a_channel.returnTo = nullptr;
			window.close();
			return;
		}
		const bool wanted = a_channel.shown && window.wantsInput();
		if (wanted == focused)
			return;
		const auto result = _client.SetOverlayFocus(page, wanted);
		// Busy: another window holds the input, so ask again next frame.
		if (!wanted || result == DMUI_RESULT_BUSY)
			return;
		if (!CheckOnce(std::format("{} input request", window.title), result, a_channel.focusFailure))
			window.close();
	}

	void HostClient::SyncShaderCompileOverlay() noexcept
	{
		SyncOverlay(
			_shaderCompileOverlay,
			"shader compilation overlay",
			_shaderCompile.Observe(),
			ShaderCompileOverlay::Options());
	}

	void HostClient::SyncFeatureStatusOverlay() noexcept
	{
		const bool wanted = std::ranges::any_of(FeatureManager::Get().GetAll(), [](const Feature* a_feature) { return ShowsStatusOverlay(*a_feature); });
		// Bottom-right, clear of the top-centered shader compile window.
		constexpr dmui::OverlayOptions kOptions{
			.anchor = dmui::Anchor::kBottomRight,
			.offset = { 1.0f, 1.0f },
			.size = { 25.0f, 0.0f },
			.opacity = 0.85f
		};
		SyncOverlay(_featureStatusOverlay, "feature status overlay", wanted, kOptions);
	}

	void HostClient::SyncOverlay(
		OverlayChannel& a_overlay,
		std::string_view a_name,
		bool a_wanted,
		const dmui::OverlayOptions& a_options) noexcept
	{
		if (!a_overlay.page)
			return;
		const auto page = a_overlay.page->handle;
		// Hosts reject options their ABI lacks; never show an unconfigured overlay.
		if (a_wanted && !CheckOnce(std::format("{} configuration", a_name), _client.ConfigureOverlay(page, a_options), a_overlay.failure))
			return;
		if (a_overlay.demanded != a_wanted && CheckOnce(std::format("{} frame demand", a_name), _client.SetFrameDemand(page, a_wanted), a_overlay.failure))
			a_overlay.demanded = a_wanted;
	}

	void HostClient::ObserveBinding(ActionChannel& a_channel) noexcept
	{
		if (!a_channel.bindable)
			return;
		const auto binding = _client.ActionBinding(a_channel.action);
		if (!a_channel.binding.Update(std::format("{}:{}", binding.state, binding.chord)))
			return;
		switch (binding.state) {
		case DMUI_ACTION_BINDING_BOUND:
			L->info("'{}' bound to {}", a_channel.name, binding.chord);
			break;
		case DMUI_ACTION_BINDING_UNBOUND_USER:
			L->info("'{}' is unbound by the user", a_channel.name);
			break;
		case DMUI_ACTION_BINDING_UNBOUND_DEFAULT_CONFLICT:
			L->warn("'{}' default key conflicts with another action", a_channel.name);
			break;
		case DMUI_ACTION_BINDING_UNBOUND_OVERRIDE_CONFLICT:
			L->warn("'{}' key override conflicts with another action", a_channel.name);
			break;
		case DMUI_ACTION_BINDING_UNBOUND_INVALID_OVERRIDE:
			L->warn("'{}' key override is invalid", a_channel.name);
			break;
		default:
			L->info("'{}' has no key (state {})", a_channel.name, binding.state);
			break;
		}
	}

	void HostClient::SetEnabled(ActionChannel& a_channel) noexcept
	{
		if (!a_channel.enabled)
			return;
		const bool wanted = a_channel.enabled();
		if (a_channel.appliedEnabled != wanted && CheckOnce(std::format("{} switch", a_channel.name), _client.SetActionEnabled(a_channel.action, wanted), a_channel.enableFailure))
			a_channel.appliedEnabled = wanted;
	}

	void HostClient::OnD3D11Bootstrap(ID3D11Device* a_device, HWND a_window) noexcept
	{
		auto* renderDoc = features::RenderDoc::GetSingleton();
		FeatureManager::Get().RunRuntimeCallback(*renderDoc, "DearModdingUI::BindD3D11CaptureTarget", [&] {
			renderDoc->BindD3D11CaptureTarget(a_device, a_window);
		});
		Menu::Get().OnHostDeviceReady();
	}

	void HostClient::PostNotification(
		dmui::Severity a_severity,
		std::string a_message,
		float a_durationSeconds,
		std::string a_title) noexcept
	{
		if (!_client.Connected()) {
			if (a_severity == dmui::Severity::kError) {
				L->error(
					"DearModdingUI notification unavailable before host readiness/headless: {}",
					a_message);
			} else if (a_severity == dmui::Severity::kWarning) {
				L->warn(
					"DearModdingUI notification unavailable before host readiness/headless: {}",
					a_message);
			} else {
				L->info(
					"DearModdingUI notification unavailable before host readiness/headless: {}",
					a_message);
			}
			return;
		}
		Check("post notification", _client.PostNotification({ .message = a_message, .title = a_title.empty() ? "Community Shaders" : a_title.c_str(), .severity = a_severity, .durationSeconds = a_durationSeconds }));
	}

	void HostClient::ResetWindow(const Feature& a_feature) noexcept
	{
		for (const auto& channel : _windows) {
			if (channel.feature == &a_feature && channel.overlay.page)
				Check(std::format("reset {} layout", channel.window->title), _client.ResetOverlay(channel.overlay.page->handle));
		}
	}
}
