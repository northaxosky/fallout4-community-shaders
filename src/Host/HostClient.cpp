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
#include "Render/Engine.h"
#include "Render/FrameDispatcher.h"
#include "Render/ShaderInjection.h"
#include "Settings/FeatureConfig.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

#include "Editor/Effects11Editor.h"
#include "Effects11.h"
#include "Effects11Settings.h"
#include "PerformanceOverlay.h"
#include "RenderDoc.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <utility>

#include <d3d11.h>
#include <dxgi.h>

namespace cs::host
{
	namespace
	{
		bool UsesPresetCursor()
		{
			return engine::IsCinematicTonemapEnabled(engine::TonemapMode::kEffects11);
		}

		// The editor's panels draw their own surfaces on a page that spans the screen inside Skyrim's window margin.
		DMUI_ManagedOverlayOptions Effects11EditorOverlayOptions(bool a_screenPosition) noexcept
		{
			constexpr float kMargin = 12.0f;
			const auto* state = engine::GetGraphicsState();
			const float width = state ? static_cast<float>(state->screenWidth) : 0.0f;
			const float height = state ? static_cast<float>(state->screenHeight) : 0.0f;
			return {
				// Hosts before ABI 2.2 lack the unscaled anchor and scale the offset.
				.anchor = a_screenPosition ? DMUI_OVERLAY_ANCHOR_SCREEN_POSITION : DMUI_OVERLAY_ANCHOR_FREE,
				.offset = { kMargin, kMargin },
				.size = { std::max(width - 2.0f * kMargin, 0.0f), std::max(height - 2.0f * kMargin, 0.0f) },
				.minimumSize = { 0.0f, 0.0f },
				.maximumSize = { 0.0f, 0.0f },
				.opacity = 1.0f,
				.contentScale = 1.0f,
				.backgroundVisible = 0u,
				.borderVisible = 0u,
				.allowArrangement = 0u
			};
		}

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

		void DrawEnabledToggle(Feature& a_feature)
		{
			if (!a_feature.SupportsEnableToggle())
				return;
			bool enabled = a_feature.IsSwitchedOn();
			const auto state = a_feature.GetSwitchState();
			if (!state.Editable()) {
				const char* reason = state.suspended                         ? "Custom shaders are off for a required pass." :
				                     state.mode != FeatureSwitch::Mode::User ? "The scene preset controls this feature." :
				                                                               "Loaded for presets only. Enable Load on startup and restart for manual control.";
				dmui::ui::TextWrapped("Currently %s. %s Your manual setting is %s.", state.Effective(enabled) ? "on" : "off", reason, enabled ? "on" : "off");
				return;
			}
			if (ui::EditSetting({ "enabled", { .label = "Enabled" } }, enabled, a_feature.DefaultEnabled()).changed) {
				render::PostToFrame([&a_feature, enabled] {
					// The preset may have taken control since this widget was drawn.
					if (!a_feature.GetSwitchState().Editable())
						return;
					std::string error;
					if (!FeatureManager::Get().CommitLiveSettings(
							a_feature, toml::table{ { "enabled", enabled } }, settings::Scope::kImmediate,
							settings::Persist::kNow, "DearModdingUI::Enable", error))
						L->warn("{} enable switch failed: {}", a_feature.GetName(), error);
				});
			}
		}

		// One collapsed Debug section: views, feature tooling, then profiling.
		void DrawFeatureDebugSection(Feature& a_feature)
		{
			const std::string name{ a_feature.GetName() };
			const bool views = !a_feature.GetDebugViews().empty();
			const bool tooling = a_feature.HasDebugUI();
			const bool timers = ProfilingRenderer::HasFeatureTimers(name);
			if (!views && !tooling && !timers)
				return;
			const auto id = std::format("feature-debug-{}", name);
			const ui::Section section{ id.c_str(), "Debug", ui::Collapsible{ std::size_t{ views } + tooling + timers } };
			if (!section)
				return;
			if (views)
				Menu::Get().DrawDebugViewSelector(a_feature);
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
		for (auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
			if (!feature || !feature->IsInMenu())
				continue;
			inputs.push_back(DescribeFeature(*feature));
			features.push_back(feature);
		}

		auto catalog = BuildPageCatalog(inputs);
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
				.kind = page->descriptor.kind == HostPageKind::kOverlay ||
				                page->descriptor.kind == HostPageKind::kShaderCompileOverlay ||
				                page->descriptor.kind == HostPageKind::kFeatureStatusOverlay ||
				                page->descriptor.kind == HostPageKind::kEffects11EditorOverlay ?
				            DMUI_PAGE_KIND_OVERLAY :
				            DMUI_PAGE_KIND_SETTINGS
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
			if (stored->descriptor.kind == HostPageKind::kOverlay)
				_performanceOverlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kShaderCompileOverlay)
				_shaderCompileOverlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kFeatureStatusOverlay)
				_featureStatusOverlay.page = stored;
			else if (stored->descriptor.kind == HostPageKind::kEffects11EditorOverlay)
				_effects11Editor.page = stored;
		}
		return true;
	}

	bool HostClient::RegisterActionsAndObservers()
	{
		bool succeeded = true;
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
		HotkeyChannel& a_channel,
		const char* a_id,
		const char* a_displayName,
		const char* a_suggestedChord,
		std::function<void(bool)> a_callback,
		std::function<bool()> a_enabled,
		DMUI_HotkeyContextPolicy a_contextPolicy)
	{
		a_channel.enabled = std::move(a_enabled);
		a_channel.handle = _client.AddHotkeyAction(
			a_id, a_displayName, a_suggestedChord, a_callback, a_contextPolicy);
		// The host owns the chord grammar; keep the action listed for user binding.
		if (!a_channel.handle && _client.LastResult() == DMUI_RESULT_UNKNOWN_CHORD) {
			L->warn("DearModdingUI rejected {} hotkey '{}'; registering it unbound", a_channel.name, a_suggestedChord);
			a_channel.handle = _client.AddHotkeyAction(
				a_id, a_displayName, "none", std::move(a_callback), a_contextPolicy);
		}
		if (!a_channel.handle) {
			LogFailure(std::format("register {} hotkey", a_channel.name));
			return;
		}
		SetHotkeyEnabled(a_channel);
	}

	void HostClient::RegisterHotkeys()
	{
		auto* performance = features::PerformanceOverlay::GetSingleton();
		RegisterHotkey(_hotkeys[kOverlay], "dearmodding.cs.performance-overlay.toggle", "Toggle Performance Overlay", performance->SuggestedToggleHotkey().c_str(), [this](bool pressed) {
				auto* feature = features::PerformanceOverlay::GetSingleton();
				if (pressed &&
					_registrationComplete.load(std::memory_order_acquire) &&
					feature->IsHealthy() &&
					feature->IsOverlayActive()) {
					_overlayVisible.store(
						!_overlayVisible.load(std::memory_order_relaxed),
						std::memory_order_relaxed);
				} }, [performance] { return performance->IsHealthy() && performance->IsOverlayActive(); });

		auto* renderDoc = features::RenderDoc::GetSingleton();
		// Multi-frame capture wins conflicting defaults by registering first.
		RegisterHotkey(_hotkeys[kMultiCapture], "dearmodding.cs.renderdoc.multi-capture", "Capture Configured Frames (alternate)", renderDoc->SuggestedMultiCaptureHotkey().c_str(), [this, renderDoc](bool pressed) {
				if (pressed &&
					_registrationComplete.load(std::memory_order_acquire) &&
					renderDoc->IsHealthy() &&
					renderDoc->CaptureHotkeysEnabled())
					renderDoc->TriggerMultiFrameCapture(); }, [renderDoc] { return renderDoc->IsHealthy() && renderDoc->CaptureHotkeysEnabled(); });

		RegisterHotkey(_hotkeys[kCapture], "dearmodding.cs.renderdoc.capture", "Capture Configured Frames", renderDoc->SuggestedCaptureHotkey().c_str(), [this, renderDoc](bool pressed) {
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

		if (_client.AbiMinor() >= 2)
			RegisterHotkey(_hotkeys[kPresetCursor], "dearmodding.cs.effects11.cursor", "Show Effects11 Cursor", "none", [this](bool pressed) {
					if (pressed && _registrationComplete.load(std::memory_order_acquire))
						_requestCursor = true; }, UsesPresetCursor);

		// Always active, so they also reach the editor while its page holds overlay focus.
		auto* effects11 = Effects11::GetSingleton();
		RegisterHotkey(_hotkeys[kEffects11Editor], "dearmodding.cs.effects11.editor", "Toggle Effects 11 Editor", "none", [this](bool pressed) {
				if (pressed && _registrationComplete.load(std::memory_order_acquire))
					Effects11Editor::GetSingleton().Toggle(); }, [effects11] { return effects11->IsHealthy(); }, DMUI_HOTKEY_CONTEXT_ALWAYS);

		RegisterHotkey(_hotkeys[kEffects11Toggle], "dearmodding.cs.effects11.toggle", "Toggle Effects 11", "none", [this, effects11](bool pressed) {
				if (pressed && _registrationComplete.load(std::memory_order_acquire) && effects11->IsLoaded())
					effects11->ToggleEnabled(); }, [effects11] { return effects11->IsHealthy(); }, DMUI_HOTKEY_CONTEXT_ALWAYS);

		RegisterHotkey(_hotkeys[kDump], "dearmodding.cs.logging.dump", "Dump Community Shaders Log", log::GetDumpHotkey().c_str(), [this](bool pressed) {
				if (pressed &&
					_registrationComplete.load(std::memory_order_acquire))
					telemetry::pump::RequestDump(); }, [] { return true; }, DMUI_HOTKEY_CONTEXT_ALWAYS);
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
		case HostPageKind::kOverlay:
			DrawOverlayPage();
			break;
		case HostPageKind::kShaderCompileOverlay:
			DrawShaderCompileOverlayPage();
			break;
		case HostPageKind::kFeatureStatusOverlay:
			DrawFeatureStatusOverlayPage();
			break;
		case HostPageKind::kEffects11EditorOverlay:
			DrawEffects11EditorPage();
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

		const auto isComparing = [&] {
			return settings::liveComparisonActive && a_feature.SharesLiveSettings();
		};

		// Enabled toggle, settings and Debug section, saved once an edit completes.
		const auto drawControls = [&]() -> bool {
			if (!FeatureManager::Get().PrepareMenuCallback(
					a_feature, "DearModdingUI::DrawSettings"))
				return false;
			CS_FEATURE_ZONE(&a_feature, "DrawSettings");
			const bool comparing = isComparing();
			constexpr auto failed = "Feature settings callback failed";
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
		const auto comparing = isComparing();
		const dmui::DisabledScope disabled{ comparing || !resetState.modified };
		const auto restore = ui::DrawActionField(
			{ "feature-reset", { .label = "Restore defaults", .help = "Resets every setting on this page to its default." } },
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

	void HostClient::DrawOverlayPage()
	{
		if (!_overlayVisible.load(std::memory_order_relaxed))
			return;
		DrawFeatureOverlay(*features::PerformanceOverlay::GetSingleton());
	}

	void HostClient::DrawShaderCompileOverlayPage()
	{
		_shaderCompile.Draw();
	}

	void HostClient::DrawFeatureStatusOverlayPage()
	{
		if (_cursorFocused) {
			features::effects::SetPointer(dmui::ui::GetPointerState());
			dmui::ui::Text("%s", "Effects11 cursor. Press Esc to close.");
		}
		for (auto* feature : FeatureManager::Get().GetAll()) {
			if (ShowsStatusOverlay(*feature))
				DrawFeatureOverlay(*feature);
		}
	}

	void HostClient::DrawEffects11EditorPage()
	{
		// The focused page owns the pointer, as the cursor overlay does.
		if (_editorFocused && UsesPresetCursor())
			features::effects::SetPointer(dmui::ui::GetPointerState());
		auto& manager = FeatureManager::Get();
		auto& feature = *Effects11::GetSingleton();
		if (manager.PrepareRuntimeCallback(feature, "DearModdingUI::DrawEffects11Editor"))
			manager.QuarantineOnThrow(feature, "DearModdingUI::DrawEffects11Editor", [] { Effects11Editor::GetSingleton().Draw(); });
	}

	void HostClient::DrawFeatureOverlay(Feature& a_feature)
	{
		auto& manager = FeatureManager::Get();
		if (manager.PrepareRuntimeCallback(a_feature, "DearModdingUI::DrawOverlay"))
			manager.QuarantineOnThrow(a_feature, "DearModdingUI::DrawOverlay", [&] { a_feature.DrawOverlay(); });
	}

	bool HostClient::ShowsStatusOverlay(const Feature& a_feature) noexcept
	{
		// Performance Overlay's flag means "has content"; it owns its own window.
		return &a_feature != features::PerformanceOverlay::GetSingleton() && a_feature.IsHealthy() && a_feature.IsOverlayActive();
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
				                         (_overlayVisible.load(std::memory_order_relaxed) && performance->IsHealthy() && performance->IsOverlayActive());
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
			// Bindings change only through host UI and are only logged.
			if (_bindingPollCountdown == 0) {
				_bindingPollCountdown = kBindingPollFrames;
				ObserveHotkeyBindings();
			} else {
				--_bindingPollCountdown;
			}
			SyncPerformanceOverlay();
			SyncShaderCompileOverlay();
			SyncFeatureStatusOverlay();
			SyncEffects11Editor();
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

	void HostClient::ObservePageActivity(
		const dmui::PageActivity& a_activity) noexcept
	{
		if (a_activity.kind != dmui::PageActivityKind::kDeactivated &&
			a_activity.kind != dmui::PageActivityKind::kChanged)
			return;
		Menu::Get().ReleaseDebugImages();

		for (const auto& page : _pages) {
			if (page->handle != a_activity.previousPage || !page->feature)
				continue;
			auto& feature = *page->feature;
			auto& manager = FeatureManager::Get();
			constexpr std::string_view phase = "DearModdingUI::SaveSettings";
			// Inactive features draw editable settings, so they must also flush.
			if (!manager.PrepareMenuCallback(feature, phase))
				return;
			try {
				manager.CommitEdits(feature, true);
			} catch (...) {
				manager.QuarantineRuntimeCallback(feature, phase, util::CurrentExceptionMessage());
			}
			return;
		}
	}

	void HostClient::SyncPerformanceOverlay() noexcept
	{
		auto* performance = features::PerformanceOverlay::GetSingleton();
		const bool wanted =
			_overlayVisible.load(std::memory_order_relaxed) &&
			performance->IsHealthy() &&
			performance->IsOverlayActive();
		SyncOverlay(
			_performanceOverlay,
			"performance overlay",
			wanted,
			performance->ManagedOverlayOptions());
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
		// DMUI only exposes world clicks to a focused overlay, never to a settings page.
		if (!_featureStatusOverlay.page)
			return;
		const auto page = _featureStatusOverlay.page->handle;
		// One page holds overlay focus, and the open editor's page forwards the pointer itself.
		const bool editorOpen = Effects11Editor::GetSingleton().IsOpen();
		if (_cursorFocused) {
			const auto focus = _client.QueryOverlayFocus(page);
			if (!focus || !focus->focused || !UsesPresetCursor() || editorOpen) {
				if ((!focus || focus->focused) && !_client.ReleaseOverlayFocus(page))
					LogFailure("release Effects11 cursor");
				_cursorFocused = false;
				features::effects::SetPointer({});
			}
		}
		const bool request = _requestCursor.exchange(false) && UsesPresetCursor() && !editorOpen;
		const bool wanted = request || _cursorFocused || std::ranges::any_of(FeatureManager::Get().GetAll(), [](const Feature* a_feature) { return ShowsStatusOverlay(*a_feature); });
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
		if (request && _featureStatusOverlay.demand.Requested()) {
			_cursorFocused = _client.RequestOverlayFocus(page);
			if (!_cursorFocused)
				LogFailure("request Effects11 cursor");
		}
	}

	void HostClient::SyncEffects11Editor() noexcept
	{
		if (!_effects11Editor.page)
			return;
		auto& editor = Effects11Editor::GetSingleton();
		const auto page = _effects11Editor.page->handle;
		if (_editorFocused) {
			// Esc, the shell, a load or the host ended focus: the editor closes with it.
			const auto focus = _client.QueryOverlayFocus(page);
			const bool lost = !focus || !focus->focused;
			if (lost)
				editor.Close();
			if (!editor.IsOpen()) {
				if (!lost && !_client.ReleaseOverlayFocus(page))
					LogFailure("release Effects 11 editor focus");
				_editorFocused = false;
				features::effects::SetPointer({});
			}
		}
		const bool wanted = editor.IsOpen();
		SyncOverlay(_effects11Editor, "Effects 11 editor", wanted, Effects11EditorOverlayOptions(_client.AbiMinor() >= 2));
		if (!wanted || _editorFocused)
			return;
		// Never leave the editor open on a page the host does not show.
		if (!_effects11Editor.demand.Requested()) {
			editor.Close();
			return;
		}
		if (_client.RequestOverlayFocus(page)) {
			_editorFocused = true;
			_editorFocusFailure.Reset();
			return;
		}
		// Busy while the shell is visible or the cursor overlay still holds focus; asked again next frame.
		if (_client.LastResult() == DMUI_RESULT_BUSY)
			return;
		LogFailureOnce("Effects 11 editor focus request", _editorFocusFailure);
		editor.Close();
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

	void HostClient::ResetOverlay() noexcept
	{
		if (_performanceOverlay.page && !_client.ResetOverlay(_performanceOverlay.page->handle))
			LogFailure("reset performance overlay layout");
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
