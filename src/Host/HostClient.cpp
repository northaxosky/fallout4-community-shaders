#include "Host/HostClient.h"

#include "Feature.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/ProfilingRenderer.h"
#include "Menu/Section.h"
#include "Menu/SettingField.h"
#include "Menu/SettingsEdit.h"
#include "Menu/SettingsLayout.h"
#include "Plugin.h"
#include "Render/FrameDispatcher.h"
#include "Settings/FeatureConfig.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

#include "CSEditor.h"
#include "PerformanceOverlay.h"
#include "RenderDoc.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include <d3d11.h>
#include <dxgi.h>

namespace cs::host
{
	namespace
	{
		constexpr std::uint32_t kBindingPollFrames = 120;
		constexpr std::uint32_t kStartupNoticeMilliseconds = 10000;

		constexpr dmui::ClientOptions kClientOptions{
			.capabilities = DMUI_CLIENT_CAPABILITY_RENDERER_REPLACEMENT
		};

		auto* L = cs::log::Get("cs.host");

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
			const ui::FieldPage page{ restartSettings };
			DrawEditing(a_feature, [&] {
				const dmui::DisabledScope disabled{ IsComparing(a_feature) };
				a_draw();
			});
		}

		void DrawEnabledToggle(Feature& a_feature)
		{
			if (!a_feature.SupportsEnableToggle())
				return;
			bool enabled = a_feature.IsSwitchedOn();
			if (ui::EditSetting({ "enabled", { .label = "Enabled" } }, enabled, a_feature.BaseEnabled()).changed)
				HostClient::PostSwitch(a_feature, "enabled", enabled);
		}

		void StepHistory(bool a_undo)
		{
			render::PostToFrame([a_undo] {
				auto& history = FeatureManager::Get().History();
				const auto stepped = a_undo ? history.Undo() : history.Redo();
				if (!stepped)
					Menu::ShowToast(stepped.error(), 6.0, DMUI_STATUS_SEVERITY_ERROR);
				else if (*stepped)
					Menu::ShowToast(std::format("{}: {}", a_undo ? "Undid" : "Redid", **stepped), 2.5);
				else
					Menu::ShowToast(a_undo ? "Nothing to undo" : "Nothing to redo", 2.5);
			});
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
			const ui::Section section{ id.c_str(), "Debug", ui::Collapsible{ std::size_t{ views } + !overrides.empty() + tooling + timers } };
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

	HostClient::FrameDemandAction HostClient::FrameDemandTracker::Next(bool a_wanted) const noexcept
	{
		if (a_wanted == _requested)
			return FrameDemandAction::kNone;
		return a_wanted ? FrameDemandAction::kRequest : FrameDemandAction::kRelease;
	}

	void HostClient::FrameDemandTracker::Complete(FrameDemandAction a_action, bool a_succeeded) noexcept
	{
		if (!a_succeeded)
			return;
		if (a_action == FrameDemandAction::kRequest)
			_requested = true;
		else if (a_action == FrameDemandAction::kRelease)
			_requested = false;
	}

	HostClient::HostClient() :
		_client(
			"dearmodding.community-shaders",
			"Community Shaders",
			{ Plugin::VERSION[0], Plugin::VERSION[1] },
			kClientIconName,
			{},
			kClientOptions)
	{}

	HostClient& HostClient::Get()
	{
		static HostClient instance;
		return instance;
	}

	void HostClient::PostSwitch(Feature& a_feature, std::string_view a_key, bool a_on)
	{
		render::PostToFrame([&a_feature, a_key, a_on] {
			std::string error;
			if (!FeatureManager::Get().CommitLiveSettings(
					a_feature, toml::table{ { a_key, a_on } }, settings::Scope::kImmediate,
					settings::Persist::kNow, "DearModdingUI::PostSwitch", error))
				L->warn("{} {} switch failed: {}", a_feature.GetName(), a_key, error);
		});
	}

	void HostClient::DiscoverAndRegister() noexcept
	{
		try {
			_registrationComplete.store(false, std::memory_order_release);
			if (!_client.Connect()) {
				if (!_client.HostPresent()) {
					L->info(
						"DearModdingUI host not found; Community Shaders is running headless "
						"(no menu, overlay, or diagnostic hotkeys)");
				} else {
					L->warn(
						"DearModdingUI connection rejected: {}; Community Shaders is running "
						"headless (no menu, overlay, or diagnostic hotkeys)",
						DMUI_ResultToString(_client.LastResult()));
				}
				return;
			}
			if (!RegisterPages()) {
				(void)_client.SetStatus(
					DMUI_STATUS_SEVERITY_ERROR,
					"Community Shaders menu unavailable. Restart and check FO4CommunityShaders.log.");
				L->error(
					"DearModdingUI page registration was only partially accepted; "
					"registered callbacks remain disabled");
				return;
			}
			if (!RegisterActionsAndObservers()) {
				(void)_client.SetStatus(
					DMUI_STATUS_SEVERITY_ERROR,
					"Community Shaders menu unavailable. Restart and check FO4CommunityShaders.log.");
				L->error(
					"DearModdingUI registration was only partially accepted; "
					"Community Shaders callbacks remain disabled");
				return;
			}
			RegisterHotkeys();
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
			if (!_client.AddCategory({ .id = category.id.c_str(),
					.displayName = category.displayName.c_str(),
					.sortKey = category.sortKey,
					.iconName = category.iconName.c_str() })) {
				LogFailure("register category");
				return false;
			}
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
			const dmui::PageDescriptor pageDescriptor{
				.id = page->descriptor.id.c_str(),
				.displayName = page->descriptor.displayName.c_str(),
				.categoryId = page->descriptor.categoryId.c_str(),
				.summary = page->descriptor.summary.c_str(),
				.sortKey = page->descriptor.sortKey,
				.kind = IsManagedOverlay(page->descriptor.kind) ? DMUI_PAGE_KIND_OVERLAY : DMUI_PAGE_KIND_SETTINGS
			};
			_pages.push_back(std::move(page));
			auto* stored = _pages.back().get();
			const auto handle = _client.AddPage(
				pageDescriptor,
				[this, stored] {
					if (_registrationComplete.load(std::memory_order_acquire))
						DrawPage(*stored);
				});
			if (!handle) {
				LogFailure("register page");
				return false;
			}
			stored->handle = *handle;
			if (stored->descriptor.kind == HostPageKind::kFeatureWindow)
				_windows[stored->descriptor.featureIndex].overlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kShaderCompileOverlay)
				_shaderCompileOverlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kFeatureStatusOverlay)
				_featureStatusOverlay.page = stored;
		}
		return true;
	}

	bool HostClient::RegisterActionsAndObservers()
	{
		bool succeeded = true;
		const auto addStep = [&](const char* a_id, const char* a_label, const char* a_icon, const char* a_tooltip, bool a_undo, std::int32_t a_sortKey) {
			const auto step = [this, a_undo] {
				if (_registrationComplete.load(std::memory_order_acquire))
					StepHistory(a_undo);
			};
			if (_client.AddAction(a_id, a_label, a_icon, a_tooltip, step, a_sortKey))
				return;
			LogFailure(std::format("register {} action", a_label));
			succeeded = false;
		};
		addStep("undo", "Undo", "arrow-u-up-left", "Undo the last change to a feature's settings", true, 10);
		addStep("redo", "Redo", "arrow-u-up-right", "Redo the change you undid", false, 20);
		if (!_client.AddAction(
				"clear-shader-cache",
				"Clear Shader Cache",
				"trash",
				"",
				[this] {
					if (_registrationComplete.load(std::memory_order_acquire))
						Menu::Get().RequestClearShaderCache();
				},
				100)) {
			LogFailure("register Clear Shader Cache action");
			succeeded = false;
		}
		if (!_client.AddFrameObserver([this] {
				if (_registrationComplete.load(std::memory_order_acquire))
					ObserveFrame();
			})) {
			LogFailure("register frame observer");
			succeeded = false;
		}
		if (!_client.AddPageActivityObserver(
				[this](const dmui::PageActivity& activity) {
					if (_registrationComplete.load(std::memory_order_acquire))
						ObservePageActivity(activity);
				})) {
			LogFailure("register page activity observer");
			succeeded = false;
		}
		return succeeded;
	}

	void HostClient::RegisterHotkey(
		const char* a_name,
		const char* a_id,
		const char* a_displayName,
		const char* a_suggestedChord,
		std::function<void(bool)> a_callback,
		std::function<bool()> a_enabled,
		DMUI_HotkeyContextPolicy a_contextPolicy)
	{
		auto& channel = _hotkeys.emplace_back();
		channel.name = a_name;
		channel.enabled = std::move(a_enabled);
		channel.handle = _client.AddHotkeyAction(
			a_id, a_displayName, a_suggestedChord, a_callback, a_contextPolicy);
		// The host owns the chord grammar; keep the action listed for user binding.
		if (!channel.handle && _client.LastResult() == DMUI_RESULT_UNKNOWN_CHORD) {
			L->warn("DearModdingUI rejected {} hotkey '{}'; registering it unbound", channel.name, a_suggestedChord);
			channel.handle = _client.AddHotkeyAction(
				a_id, a_displayName, "none", std::move(a_callback), a_contextPolicy);
		}
		if (!channel.handle) {
			LogFailure(std::format("register {} hotkey", channel.name));
			return;
		}
		SetHotkeyEnabled(channel);
	}

	void HostClient::RegisterHotkeys()
	{
		for (const auto& channel : _windows) {
			auto* feature = channel.feature;
			const auto* window = channel.window;
			const auto& hotkey = window->hotkey;
			RegisterHotkey(window->name, hotkey.id, hotkey.displayName, hotkey.chord.c_str(), [this, feature, window](bool pressed) {
					if (pressed && _registrationComplete.load(std::memory_order_acquire) && feature->IsHealthy())
						window->toggle(); }, [feature] { return feature->IsHealthy(); }, hotkey.context);
		}

		auto* editor = features::CSEditor::GetSingleton();
		RegisterHotkey("Weather Window", "dearmodding.cs.cs-editor.weather-window.toggle", "Toggle Weather Window", "Shift+F10", [this, editor](bool pressed) {
				if (pressed && _registrationComplete.load(std::memory_order_acquire) && editor->IsHealthy())
					PostSwitch(*editor, "showWeatherWindow", !editor->GetSettings().showWeatherWindow); }, [editor] { return editor->IsHealthy(); });

		RegisterHotkey("custom shaders", "dearmodding.cs.shaders.toggle", "Toggle Custom Shaders", "NumpadMultiply", [this](bool pressed) {
				if (pressed && _registrationComplete.load(std::memory_order_acquire))
					Menu::ToggleCustomShaders(); }, [] { return !settings::liveComparisonActive.load(std::memory_order_acquire); });

		const auto registerStep = [this](const char* a_label, const char* a_id, const char* a_name, const char* a_chord, std::function<bool()> a_enabled, std::function<void()> a_step) {
			RegisterHotkey(
				a_label, a_id, a_name, a_chord, [this, step = std::move(a_step)](bool pressed) {
					if (pressed && _registrationComplete.load(std::memory_order_acquire))
						step(); },
				std::move(a_enabled), DMUI_HOTKEY_CONTEXT_ALWAYS);
		};
		const auto pageDrawn = [this] { return _pageDrawn; };
		registerStep("undo", "dearmodding.cs.settings.undo", "Undo Setting Change", "Ctrl+Z", pageDrawn, [this] { StepHistory(true); });
		registerStep("redo", "dearmodding.cs.settings.redo", "Redo Setting Change", "Ctrl+Y", pageDrawn, [this] { StepHistory(false); });

		auto* renderDoc = features::RenderDoc::GetSingleton();
		// Multi-frame capture wins conflicting defaults by registering first.
		RegisterHotkey("RenderDoc multi-frame capture", "dearmodding.cs.renderdoc.multi-capture", "Capture Configured Frames (alternate)", renderDoc->SuggestedMultiCaptureHotkey().c_str(), [this, renderDoc](bool pressed) {
				if (pressed &&
					_registrationComplete.load(std::memory_order_acquire) &&
					renderDoc->IsHealthy() &&
					renderDoc->CaptureHotkeysEnabled())
					renderDoc->TriggerMultiFrameCapture(); }, [renderDoc] { return renderDoc->IsHealthy() && renderDoc->CaptureHotkeysEnabled(); });

		RegisterHotkey("RenderDoc single-frame capture", "dearmodding.cs.renderdoc.capture", "Capture Configured Frames", renderDoc->SuggestedCaptureHotkey().c_str(), [this, renderDoc](bool pressed) {
				if (pressed &&
					_registrationComplete.load(std::memory_order_acquire) &&
					renderDoc->IsHealthy() &&
					renderDoc->CaptureHotkeysEnabled())
					renderDoc->TriggerCapture(); }, [renderDoc] { return renderDoc->IsHealthy() && renderDoc->CaptureHotkeysEnabled(); });

		if (renderDoc->SuggestedCaptureHotkey() ==
			renderDoc->SuggestedMultiCaptureHotkey()) {
			L->warn(
				"RenderDoc capture hotkeys both suggest '{}'; multi-frame capture "
				"takes precedence unless the host override changes either binding",
				renderDoc->SuggestedMultiCaptureHotkey());
		}

		RegisterHotkey("telemetry dump", "dearmodding.cs.logging.dump", "Dump Community Shaders Log", log::GetDumpHotkey().c_str(), [this](bool pressed) {
				if (pressed &&
					_registrationComplete.load(std::memory_order_acquire))
					telemetry::pump::RequestDump(); }, [] { return true; }, DMUI_HOTKEY_CONTEXT_ALWAYS);

		// Last, so a player's own Page Up or Page Down binding wins.
		const auto blocking = [] { return Menu::blocksShaders.load(std::memory_order_relaxed); };
		registerStep("block previous shader", "dearmodding.cs.shaders.block-previous", "Block Previous Shader", "PageUp", blocking, [] { Menu::StepBlockedShader(false); });
		registerStep("block next shader", "dearmodding.cs.shaders.block-next", "Block Next Shader", "PageDown", blocking, [] { Menu::StepBlockedShader(true); });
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
			if (!_client.ReportDiagnostic({ DMUI_STATUS_SEVERITY_ERROR,
					scope.c_str(),
					"Feature unavailable",
					detail.c_str() })) {
				LogFailure("report feature diagnostic");
			}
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
		if (!_client.SetStatus(
				failed ? DMUI_STATUS_SEVERITY_WARNING : DMUI_STATUS_SEVERITY_INFO,
				status.c_str())) {
			LogFailure("publish client status");
		}
	}

	void HostClient::DrawPage(Page& a_page)
	{
		_pageDrawn |= !IsManagedOverlay(a_page.descriptor.kind);
		switch (a_page.descriptor.kind) {
		case HostPageKind::kHome:
			Menu::Get().DrawHome(_client);
			break;
		case HostPageKind::kAdvanced:
			Menu::Get().DrawAdvanced(_client);
			break;
		case HostPageKind::kProfiling:
			DrawProfilingPage(a_page.feature);
			break;
		case HostPageKind::kPresets:
			Menu::Get().DrawPresets(_client);
			break;
		case HostPageKind::kChangelog:
			Menu::Get().DrawChangelog(_client);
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
		constexpr ui::Collapsible open{ .expandedByDefault = true, .framed = false };
		if (const ui::Section section{ "profiling-timings", "Pass Timings", open }; section)
			ProfilingRenderer::RenderStatistics();
		if (!a_overlay)
			return;
		if (const ui::Section section{ "profiling-overlay", "Performance Overlay", open }; section)
			DrawFeaturePage(*a_overlay);
	}

	void HostClient::DrawFeaturePage(Feature& a_feature)
	{
		// A failure quarantines the feature and posts a diagnostic first.
		const auto guard = [this, &a_feature](std::string_view a_phase, const char* a_summary, auto&& a_fn) -> decltype(auto) {
			return FeatureManager::Get().QuarantineOnThrow(a_feature, a_phase, a_fn, [&](const std::string& a_reason) {
				if (!_client.ReportDiagnostic({ DMUI_STATUS_SEVERITY_ERROR,
						a_feature.GetName().data(),
						a_summary,
						a_reason.c_str() }))
					LogFailure("report feature callback diagnostic");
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
				const dmui::DisabledScope disabled{ comparing };
				guard("DearModdingUI::DrawSettings", failed, [&] {
					DrawEnabledToggle(a_feature);
					a_feature.DrawSettings();
				});
				guard("DearModdingUI::DrawDebug", failed, [&] { DrawFeatureDebugSection(a_feature); });
			});
			return true;
		};

		const bool loadAtBoot = feature_config::LoadsAtStartup(a_feature.GetConfigKey());
		const auto& state = a_feature.GetState();
		if (!ui::DrawTable(_client, std::format("feature-settings-{}", a_feature.GetName()).c_str(), [&] {
				if (state.runtimeState == FeatureRuntimeState::kFailed ||
					state.runtimeState == FeatureRuntimeState::kDegraded) {
					return ui::DrawRow(_client, "feature-failure", state.runtimeState == FeatureRuntimeState::kFailed ? "Error" : "Warning", "", dmui::RowPresentation::Layout::kFullSpan, [&](auto&) -> bool {
				const auto tone =
					state.runtimeState == FeatureRuntimeState::kFailed ?
						dmui::TextTone::kStatusError :
						dmui::TextTone::kStatusWarning;
				if (!dmui::DrawStyledText(
						_client,
						state.detail.empty() ?
							"See the log for details." :
							state.detail,
						{ .tone = tone })) {
					LogFailure("draw feature failure detail");
					return false;
				}
				return true; });
				}

				if (state.runtimeState == FeatureRuntimeState::kActive && !state.detail.empty() &&
					!ui::DrawRow(_client, "feature-note", "Status", "", dmui::RowPresentation::Layout::kFullSpan, [&](auto&) -> bool {
						if (!dmui::DrawStyledText(_client, state.detail, { .wrapped = true })) {
							LogFailure("draw feature note");
							return false;
						}
						return true; }))
					return false;

				if (!a_feature.IsActive()) {
					return ui::DrawRow(_client, "inactive-feature", "Availability", "", dmui::RowPresentation::Layout::kFullSpan, [&](auto&) -> bool {
			if (!state.detail.empty()) {
				if (!dmui::DrawStyledText(
						_client,
						state.detail,
						{ .tone = dmui::TextTone::kStatusWarning })) {
					LogFailure("draw feature availability detail");
					return false;
				}
			} else if (a_feature.IsInstalled()) {
				if (loadAtBoot) {
					if (!dmui::DrawStyledText(
							_client,
							"This feature will be available after restart.",
							{ .tone =
									dmui::TextTone::kStatusRestartNeeded })) {
						LogFailure("draw feature restart availability");
						return false;
					}
				} else {
					if (!dmui::DrawStyledText(
							_client,
							"Not loaded. Enable it in Advanced > Load on startup, then restart.",
							{ .tone = dmui::TextTone::kStatusDisable })) {
						LogFailure("draw feature disabled availability");
						return false;
					}
				}
			}
			return true; });
				}

				if (const std::string name{ a_feature.GetName() }; ProfilingRenderer::HasFeatureCost(name)) {
					return ui::DrawRow(_client, "feature-cost", "Frame cost", "Average time this feature's own passes take each frame. Code it adds to the game's shaders is not counted. The Debug section has the breakdown.", [&](auto&) {
						ProfilingRenderer::RenderFeatureCost(name);
						return true;
					});
				}

				return true;
			}))
			LogFailure("draw feature settings table");

		// Fields cannot nest in a host row, so the failure UI and controls sit outside the table.
		const auto restartSettings = a_feature.RestartPending();
		const ui::FieldPage page{ restartSettings };
		if (state.runtimeState == FeatureRuntimeState::kFailed ||
			state.runtimeState == FeatureRuntimeState::kDegraded) {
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
		const dmui::DisabledScope disabled{ comparing || !resetState.modified };
		const auto restore = ui::DrawActionField(
			{ "feature-reset", { .label = "Restore defaults", .help = "Resets every setting on this page to its default, or to the value of an enabled preset." } },
			[](const char* a_label) {
				const bool pressed = dmui::ui::Button(std::format("Restore{}", a_label).c_str());
				return ui::EditResult{ pressed, pressed };
			});
		if (restore.changed) {
			render::PostToFrame([&a_feature, guard] {
				guard("DearModdingUI::RestoreDefaultSettings", "Feature reset callback failed", [&] {
					std::string error;
					if (!FeatureManager::Get().RestoreDefaults(a_feature, error))
						L->warn("{} restore defaults failed: {}", a_feature.GetName(), error);
				});
			});
		}
	}

	void HostClient::DrawFeatureEditor(Feature& a_feature)
	{
		if (auto* previous = std::exchange(_editorFeature, &a_feature); previous && previous != &a_feature)
			ClosePage(*previous);
		FeatureManager::Get().RunRuntimeCallback(a_feature, "DearModdingUI::DrawEditor", [&] {
			DrawHostedControls(a_feature, [&] { a_feature.DrawEditor(); });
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
			const auto state = _client.QueryState();
			if (state && state->state == DMUI_HOST_STATE_READY &&
				!_readySeen.exchange(true)) {
				L->info(
					"DearModdingUI forwarding backend is ready; hosted pages, overlays, and "
					"hotkeys are active");
				PostStartupNotices();
			} else if (state && state->state == DMUI_HOST_STATE_UNAVAILABLE &&
					   !_unavailableLogged.exchange(true)) {
				L->warn(
					"DearModdingUI became unavailable (reason={}); Community Shaders UI is "
					"disabled for this session",
					state->unavailableReason);
			}

			RetrySwapChain();
			Menu::Get().ObserveHostFrame(_client);

			auto* performance = features::PerformanceOverlay::GetSingleton();
			FeatureManager::Get().RunRuntimeCallback(*performance, "DearModdingUI::TickHostFrame", [&] {
				// Memory is shown by the visible overlay and in telemetry only.
				const bool wantsMemory = telemetry::pump::Enabled() ||
				                         (performance->IsHealthy() && performance->settings.ShowInOverlay);
				decltype(_client.QueryVideoMemory()) videoMemory;
				if (wantsMemory)
					videoMemory = _client.QueryVideoMemory();
				if (!wantsMemory) {
					_videoMemoryFailure.Reset();
				} else if (videoMemory) {
					_videoMemoryFailure.Reset();
				} else {
					LogFailureOnce("video-memory query", _videoMemoryFailure);
				}
				performance->TickHostFrame(
					videoMemory ? videoMemory->used : 0,
					videoMemory ? videoMemory->budget : 0);
			});
			for (auto& channel : _hotkeys)
				SetHotkeyEnabled(channel);
			_pageDrawn = false;
			// Bindings change only through host UI and are only logged.
			if (_bindingPollCountdown == 0) {
				_bindingPollCountdown = kBindingPollFrames;
				ObserveHotkeyBindings();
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
			PostNotification(DMUI_STATUS_SEVERITY_WARNING,
				std::format("{} setting{} reset to defaults; see the log.", reset, reset == 1 ? " was" : "s were"),
				kStartupNoticeMilliseconds);
		auto& features = FeatureManager::Get();
		for (auto* feature : features.GetAll()) {
			features.RunRuntimeCallback(*feature, "DearModdingUI::StartupNotice", [&] {
				if (auto notice = feature->GetStartupNotice(); !notice.empty())
					PostNotification(DMUI_STATUS_SEVERITY_WARNING, std::move(notice),
						kStartupNoticeMilliseconds, std::string(feature->GetDisplayName()));
			});
		}
	}

	void HostClient::ClosePage(Feature& a_feature) noexcept
	{
		auto& manager = FeatureManager::Get();
		static constexpr std::string_view phase = "DearModdingUI::ClosePage";
		// Inactive features draw editable settings, so they must also flush.
		if (!manager.PrepareMenuCallback(a_feature, phase))
			return;
		try {
			manager.CommitEdits(a_feature, true);
			render::PostToFrame([feature = &a_feature] {
				FeatureManager::Get().RunRuntimeCallback(*feature, phase, [feature] { feature->OnPageClosed(); });
			});
		} catch (...) {
			manager.QuarantineRuntimeCallback(a_feature, phase, util::CurrentExceptionMessage());
		}
	}

	void HostClient::ClosePages(Feature* a_owner) noexcept
	{
		if (auto* editor = std::exchange(_editorFeature, nullptr))
			ClosePage(*editor);
		if (a_owner)
			ClosePage(*a_owner);
	}

	void HostClient::ObservePageActivity(
		const dmui::PageActivity& a_activity) noexcept
	{
		if (a_activity.kind != dmui::PageActivityKind::kDeactivated &&
			a_activity.kind != dmui::PageActivityKind::kChanged)
			return;
		Menu::Get().ReleaseDebugImages();
		const auto closed = std::ranges::find(_pages, a_activity.previousPage, &Page::handle);
		ClosePages(closed != _pages.end() ? (*closed)->feature : nullptr);
	}

	void HostClient::SyncWindows() noexcept
	{
		const bool menuOpen = _client.IsMenuVisible().value_or(false);
		for (auto& channel : _windows) {
			const auto& window = *channel.window;
			const bool shown = channel.feature->IsHealthy() && window.shown() && !(window.wantsInput && menuOpen);
			SyncOverlay(channel.overlay, window.name, shown, window.options());
			if (!window.wantsInput || !channel.overlay.page)
				continue;
			if (std::exchange(channel.shown, shown) && !shown)
				ClosePages(channel.feature);
			SyncWindowInput(channel);
		}
	}

	void HostClient::SyncWindowInput(WindowChannel& a_channel) noexcept
	{
		const auto page = a_channel.overlay.page->handle;
		const auto& window = *a_channel.window;
		const auto focus = _client.QueryOverlayFocus(page);
		const bool focused = focus && focus->focused;
		// The menu only borrows the input; the window returns after it.
		if (std::exchange(a_channel.focused, focused) && !focused && focus &&
			focus->endReason != DMUI_OVERLAY_FOCUS_END_RELEASED && focus->endReason != DMUI_OVERLAY_FOCUS_END_SHELL_OPENED) {
			window.close();
			return;
		}
		const bool wanted = a_channel.shown && window.wantsInput();
		if (wanted == focused)
			return;
		if (wanted ? _client.RequestOverlayFocus(page) : _client.ReleaseOverlayFocus(page)) {
			a_channel.focusFailure.Reset();
			return;
		}
		// Busy: another window holds the input, so ask again next frame.
		if (!wanted || _client.LastResult() == DMUI_RESULT_BUSY)
			return;
		LogFailureOnce(std::format("{} input request", window.name), a_channel.focusFailure);
		window.close();
	}

	void HostClient::SyncShaderCompileOverlay() noexcept
	{
		SyncOverlay(
			_shaderCompileOverlay,
			"shader compilation overlay",
			_shaderCompile.Observe(),
			ShaderCompileOverlay::ManagedOverlayOptions());
	}

	void HostClient::SyncFeatureStatusOverlay() noexcept
	{
		const bool wanted = std::ranges::any_of(FeatureManager::Get().GetAll(), [](const Feature* a_feature) { return ShowsStatusOverlay(*a_feature); });
		// Bottom-right, clear of the top-centered shader compile window.
		constexpr DMUI_ManagedOverlayOptions kOptions{
			.anchor = DMUI_OVERLAY_ANCHOR_BOTTOM_RIGHT,
			.offset = { 20.0f, 20.0f },
			.size = { 520.0f, 0.0f },
			.minimumSize = { 0.0f, 0.0f },
			.maximumSize = { 0.0f, 0.0f },
			.opacity = 0.85f,
			.contentScale = 1.0f,
			.backgroundVisible = 1u,
			.borderVisible = 1u,
			.allowArrangement = 0u
		};
		SyncOverlay(_featureStatusOverlay, "feature status overlay", wanted, kOptions);
	}

	void HostClient::SyncOverlay(
		OverlayChannel& a_overlay,
		std::string_view a_name,
		bool a_wanted,
		const DMUI_ManagedOverlayOptions& a_options) noexcept
	{
		if (!a_overlay.page)
			return;
		const auto demandAction = a_overlay.demand.Next(a_wanted);
		if (demandAction == FrameDemandAction::kRelease) {
			const bool released = _client.ReleaseFrame(a_overlay.page->handle);
			a_overlay.demand.Complete(demandAction, released);
			if (released)
				a_overlay.demandFailure.Reset();
			else
				LogFailureOnce(
					std::format("{} frame release", a_name),
					a_overlay.demandFailure);
			return;
		}
		if (!a_wanted)
			return;

		// Hosts reject options their ABI lacks; never show an unconfigured overlay.
		if (!_client.ConfigureOverlay(a_overlay.page->handle, a_options)) {
			LogFailureOnce(
				std::format("{} configuration", a_name),
				a_overlay.configurationFailure);
			return;
		}
		a_overlay.configurationFailure.Reset();
		if (demandAction == FrameDemandAction::kRequest) {
			const bool requested = _client.RequestFrame(a_overlay.page->handle);
			a_overlay.demand.Complete(demandAction, requested);
			if (requested)
				a_overlay.demandFailure.Reset();
			else
				LogFailureOnce(
					std::format("{} frame request", a_name),
					a_overlay.demandFailure);
		}
	}

	void HostClient::ObserveHotkeyBindings() noexcept
	{
		for (auto& channel : _hotkeys)
			ObserveHotkeyBinding(channel);
	}

	void HostClient::ObserveHotkeyBinding(
		HotkeyChannel& a_channel) noexcept
	{
		if (!a_channel.handle)
			return;
		const auto binding = _client.QueryHotkeyBinding(*a_channel.handle);
		if (!binding) {
			const auto snapshot = std::format(
				"query-error:{}",
				_client.LastResult());
			if (a_channel.binding.Update(snapshot))
				LogFailure(std::format("query {} hotkey", a_channel.name));
			return;
		}

		const auto snapshot = std::format(
			"{}:{}",
			binding->state,
			binding->chord);
		if (!a_channel.binding.Update(snapshot))
			return;
		switch (binding->state) {
		case DMUI_HOTKEY_BINDING_BOUND:
			L->info("{} hotkey bound to {}", a_channel.name, binding->chord);
			break;
		case DMUI_HOTKEY_BINDING_UNBOUND_USER:
			L->info("{} hotkey is unbound by the user", a_channel.name);
			break;
		case DMUI_HOTKEY_BINDING_UNBOUND_DEFAULT_CONFLICT:
			L->warn("{} hotkey default conflicts with another action", a_channel.name);
			break;
		case DMUI_HOTKEY_BINDING_UNBOUND_OVERRIDE_CONFLICT:
			L->warn("{} hotkey override conflicts with another action", a_channel.name);
			break;
		case DMUI_HOTKEY_BINDING_UNBOUND_INVALID_OVERRIDE:
			L->warn("{} hotkey override is invalid", a_channel.name);
			break;
		case DMUI_HOTKEY_BINDING_UNBOUND_NEVER_SET:
			L->warn("{} hotkey has no binding", a_channel.name);
			break;
		default:
			L->warn("{} hotkey returned unknown binding state {}", a_channel.name, binding->state);
			break;
		}
	}

	void HostClient::SetHotkeyEnabled(HotkeyChannel& a_channel) noexcept
	{
		if (!a_channel.handle)
			return;
		const bool wanted = a_channel.enabled();
		if (a_channel.appliedEnabled == wanted)
			return;
		if (_client.SetHotkeyActionEnabled(*a_channel.handle, wanted)) {
			a_channel.enableFailure.Reset();
			a_channel.appliedEnabled = wanted;
			return;
		}

		const auto result = _client.LastResult();
		if (a_channel.enableFailure.Update(result)) {
			L->warn(
				"DearModdingUI failed to update {} hotkey enablement: {}",
				a_channel.name,
				DMUI_ResultToString(result));
		}
	}

	void HostClient::OnD3D11Bootstrap(
		ID3D11Device* a_device,
		IDXGISwapChain* a_swapChain,
		HWND a_window) noexcept
	{
		auto* renderDoc = features::RenderDoc::GetSingleton();
		FeatureManager::Get().RunRuntimeCallback(*renderDoc, "DearModdingUI::BindD3D11CaptureTarget", [&] {
			renderDoc->BindD3D11CaptureTarget(a_device, a_window);
		});
		Menu::Get().OnHostDeviceReady();
		if (!_client.IsConnected())
			return;
		if (_client.AttachSwapChain(a_swapChain))
			return;
		if (_client.LastResult() == DMUI_RESULT_RENDERER_BUSY ||
			_client.LastResult() == DMUI_RESULT_HOST_NOT_READY ||
			_client.LastResult() == DMUI_RESULT_HOST_NOT_INITIALIZED) {
			const std::scoped_lock lock{ _swapChainMutex };
			if (_pendingSwapChain)
				_pendingSwapChain->Release();
			_pendingSwapChain = a_swapChain;
			_pendingSwapChain->AddRef();
			L->info("DearModdingUI renderer is busy; final swapchain handoff queued");
			return;
		}
		LogFailure("attach final swapchain");
	}

	void HostClient::RetrySwapChain() noexcept
	{
		IDXGISwapChain* pending{};
		{
			const std::scoped_lock lock{ _swapChainMutex };
			pending = _pendingSwapChain;
			if (pending)
				pending->AddRef();
		}
		if (!pending)
			return;
		const bool attached = _client.AttachSwapChain(pending);
		const auto result = _client.LastResult();
		pending->Release();
		if (!attached &&
			(result == DMUI_RESULT_RENDERER_BUSY ||
				result == DMUI_RESULT_HOST_NOT_READY ||
				result == DMUI_RESULT_HOST_NOT_INITIALIZED))
			return;
		{
			const std::scoped_lock lock{ _swapChainMutex };
			if (_pendingSwapChain) {
				_pendingSwapChain->Release();
				_pendingSwapChain = nullptr;
			}
		}
		if (!attached)
			LogFailure("retry final swapchain handoff");
	}

	void HostClient::PostNotification(
		DMUI_StatusSeverity a_severity,
		std::string a_message,
		std::uint32_t a_durationMilliseconds,
		std::string a_title) noexcept
	{
		if (!_client.IsConnected()) {
			if (a_severity == DMUI_STATUS_SEVERITY_ERROR) {
				L->error(
					"DearModdingUI notification unavailable before host readiness/headless: {}",
					a_message);
			} else if (a_severity == DMUI_STATUS_SEVERITY_WARNING) {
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
		if (!_client.PostNotification(
				a_severity,
				a_message.c_str(),
				a_durationMilliseconds,
				a_title.empty() ? "Community Shaders" : a_title.c_str())) {
			LogFailure("post notification");
		}
	}

	void HostClient::ResetWindow(const Feature& a_feature) noexcept
	{
		for (const auto& channel : _windows) {
			if (channel.feature == &a_feature && channel.overlay.page && !_client.ResetOverlay(channel.overlay.page->handle))
				LogFailure(std::format("reset {} layout", channel.window->name));
		}
	}

	void HostClient::SelectPage(HostPageKind a_kind) noexcept
	{
		for (const auto& page : _pages) {
			if (page->descriptor.kind != a_kind)
				continue;
			if (!_client.SelectPage(page->handle))
				LogFailure("select page");
			return;
		}
		L->warn("DearModdingUI select page failed: no matching page");
	}

	void HostClient::LogFailure(std::string_view a_operation) const noexcept
	{
		L->warn(
			"DearModdingUI {} failed: {}",
			a_operation,
			DMUI_ResultToString(_client.LastResult()));
	}

	void HostClient::LogFailureOnce(
		std::string_view a_operation,
		log::ChangeLatch<DMUI_Result>& a_failure) const noexcept
	{
		const auto result = _client.LastResult();
		if (a_failure.Update(result))
			L->warn("DearModdingUI {} failed: {}", a_operation, DMUI_ResultToString(result));
	}
}
