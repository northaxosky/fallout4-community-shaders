#include "Menu/Menu.h"

#include "BuildIdentity.h"
#include "Feature.h"
#include "Log.h"
#include "Menu/SettingWidgets.h"
#include "Plugin.h"
#include "Render/Engine.h"
#include "Render/FrameAnnotations.h"
#include "Render/FrameDispatcher.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderReload.h"
#include "Render/TemporalPipeline.h"
#include "Settings/FeatureConfig.h"
#include "Settings/LiveSettings.h"
#include "Settings/SettingsRegistry.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "Utils/F4SEUserDirectory.h"
#include "Utils/PathUtf8.h"
#include "Utils/ShaderCache/CacheStorage.h"
#include "Utils/StringCompare.h"

#include <DirectXTex.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <format>
#include <span>
#include <string>

namespace
{
	auto* L = cs::log::Get("cs.menu");

	// Only the edited value: the hotkey's live state stays out of the file.
	void SaveShaderOwnership(const cs::feature_config::ShaderOwnershipConfig& a_config, const toml::table& a_edit)
	{
		const auto saved = cs::feature_config::UpdateTopLevelSection(
			"shader_ownership", a_edit, cs::feature_config::SectionWrite::kMerge);
		if (saved)
			cs::render::PostToFrame([config = a_config] { cs::FeatureManager::Get().ApplyShaderOwnership(config); });
		else
			L->warn("Failed to save shader ownership: {}", saved.error);
	}

	void SaveShaderCache(std::string_view a_key, const auto& a_value)
	{
		const auto saved = cs::feature_config::UpdateTopLevelSection(
			"shader_cache", toml::table{ { a_key, a_value } }, cs::feature_config::SectionWrite::kMerge);
		if (!saved)
			L->warn("Failed to save shader_cache.{}: {}", a_key, saved.error);
	}

	// The TOML level names, capitalized.
	const auto kLogLevelOptions = [] {
		std::array<cs::ui::Option<spdlog::level::level_enum>, spdlog::level::n_levels> options;
		for (std::size_t index = 0; index < options.size(); ++index) {
			const auto level = static_cast<spdlog::level::level_enum>(index);
			std::string label(cs::log::LevelToString(level));
			label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
			options[index] = { level, std::move(label) };
		}
		return options;
	}();

	// Unsaved, so a stray key press or click never outlives the session.
	void FlipShaderOwnership(std::string a_label, auto a_flip)
	{
		cs::render::PostToFrame([label = std::move(a_label), flip = std::move(a_flip)] {
			auto config = cs::engine::GetShaderOwnershipConfig();
			const bool on = flip(config);
			cs::FeatureManager::Get().ApplyShaderOwnership(config);
			cs::Menu::ShowToast(std::format("{} {}", label, on ? "on" : "off"), 2.5f);
		});
	}
}

namespace cs
{
	void Menu::ToggleCustomShaders()
	{
		FlipShaderOwnership("Custom shaders", [](auto& a_config) { return a_config.enableShaders = !a_config.enableShaders; });
	}

	void Menu::ToggleShaderTargets(std::string a_label, std::vector<engine::ShaderInjectionTarget> a_targets)
	{
		FlipShaderOwnership(std::format("Custom {} shaders", a_label), [targets = std::move(a_targets)](auto& a_config) {
			const bool enable = !a_config.targets[targets.front()];
			for (const auto target : targets)
				a_config.targets[target] = enable;
			return enable;
		});
	}

	void Menu::StepBlockedShader(bool a_next)
	{
		render::PostToFrame([a_next] {
			const auto active = engine::GetActiveShaders();
			if (active.empty())
				return;
			const auto count = active.size();
			const auto found = static_cast<std::size_t>(std::ranges::find(active, engine::GetBlockedShader()) - active.begin());
			const auto& name = active[found == count ? (a_next ? 0 : count - 1) : (found + (a_next ? 1 : count - 1)) % count];
			engine::BlockShader(name);
			ShowToast(std::format("Blocked: {}", name), 4.0f);
		});
	}

	void Menu::DrawShaderBlocking()
	{
		const ui::Section section{ "section-shader-blocking", { .title = "Shader Blocking" } };
		if (!section)
			return;
		ui::Text("Shows one shader as the base game draws it, so you can see what it covers. Page Up and Page Down switch shaders. Never saved.", { .wrap = true });
		bool enabled = blocksShaders;
		const auto blocked = engine::GetBlockedShader();
		if (ui::PickToggle({ "block-shaders", { .label = "Block shaders" } }, enabled)) {
			blocksShaders = enabled;
			render::PostToFrame([] { engine::BlockShader({}); });
		}
		if (!enabled)
			return;
		for (const auto& name : engine::GetActiveShaders()) {
			if (ui::Selectable(name, name == blocked))
				render::PostToFrame([pick = name == blocked ? std::string{} : name] { engine::BlockShader(pick); });
		}
	}

	namespace
	{
		void DrawShaderOwnership()
		{
			const ui::Section section{ "section-shader-ownership", { .title = "Shader Ownership" } };
			if (!section)
				return;
			auto config = engine::GetShaderOwnershipConfig();
			// A comparison restores the ownership it started from.
			const ui::Disabled disabled{ cs::settings::liveComparisonActive };
			if (ui::PickToggle({ "shader-ownership-status", { .label = "Use Custom Shaders" } }, config.enableShaders))
				SaveShaderOwnership(config, toml::table{ { "enable_shaders", config.enableShaders } });
			for (const auto& target : engine::GetShaderInjectionTargets()) {
				if (ui::PickToggle({ target.name, { .label = target.label } }, config.targets[target.id]))
					SaveShaderOwnership(config, toml::table{ { "targets", toml::table{ { target.name, config.targets[target.id] } } } });
			}
		}

		void OpenCacheFolder(const std::filesystem::path& a_root)
		{
			const auto identity = a_root / shader_cache::kIdentityFileName;
			std::error_code error;
			if (!std::filesystem::exists(identity, error) && !error)
				Menu::ShowToast("The shader cache is not initialized. Restart to initialize it.", 4.0f);
			else
				Menu::OpenPath(identity, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);
		}

		void DrawShaderCache()
		{
			const ui::Section section{ "section-shader-cache", { .title = "Shader Cache" } };
			if (!section)
				return;
			static const auto startup = settings::ParseCoreSection(settings::core::kShaderCache, feature_config::GetRoot(), "shader_cache");
			static auto edited = startup;
			if (ui::PickToggle({ .id = "background-compilation",
								   .look = { .label = "Play while shaders compile", .help = "Lets you play while shaders compile. Unfinished effects look like the base game." },
								   .restartPending = edited.backgroundCompilation != startup.backgroundCompilation },
					edited.backgroundCompilation))
				SaveShaderCache("background_compilation", edited.backgroundCompilation);

			const ui::FieldSpec size{ .id = "shader-cache-size",
				.look = { .label = "Cache size limit", .help = "Above this size, the oldest shaders are deleted.", .format = "%u MiB", .clamp = true },
				.restartPending = edited.maxSizeMb != startup.maxSizeMb };
			if (ui::DrawActionField(size, [&] { return ui::EditControl(size, edited.maxSizeMb, settings::core::kShaderCache.EditRange(&settings::core::ShaderCache::maxSizeMb)); }).completed)
				SaveShaderCache("max_size_mb", static_cast<std::int64_t>(edited.maxSizeMb));

			bool reload = engine::ReloadsShadersOnSave();
			if (ui::PickToggle({ "reload-shaders", { .label = "Reload shaders on save", .help = "For shader authors. Loads your edits under Data\\Shaders while you play. Turns off when the game closes." } }, reload))
				engine::SetReloadShadersOnSave(reload);

			const auto root = shader_cache::DefaultCacheRoot();
			ui::DrawTextField({ "shader-cache-location", { .label = "Cache directory" } }, util::PathToUtf8(root));
			if (ui::DrawButtonField({ "open-shader-cache", { .label = "Open cache folder", .help = "Under MO2 this may be in Overwrite." } }, "Open"))
				OpenCacheFolder(root);
		}

		void DrawLogging()
		{
			const ui::Section section{ "section-logging", { .title = "Logging" } };
			if (!section)
				return;
			auto global = log::GlobalLevel();
			if (ui::PickChoice({ "global-log-level", { .label = "Global level" } }, global, kLogLevelOptions)) {
				log::SetGlobalLevel(global);
				static_cast<void>(log::SaveConfigToToml());
			}
			if (ui::DrawButtonField({ "open-log-folder", { .label = "Log file location" } }, "Open"))
				Menu::OpenPath(util::F4SEUserDirectory() / std::format("{}.log", Plugin::NAME), DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);

			static dmui::TextInputValue search;
			ui::TextInput("advanced-logger-search", search, { .hint = "Search logging channels...", .style = ui::TextInputStyle::kSearch });
			for (const auto& name : log::ListLoggers()) {
				if (!util::ContainsIgnoreCase(name, search.Text()))
					continue;
				const auto* logger = log::Get(name.c_str());
				auto level = logger ? logger->level() : log::GlobalLevel();
				if (ui::PickChoice({ "log-channel-" + name, { .label = name } }, level, kLogLevelOptions)) {
					log::SetLevel(name.c_str(), level);
					static_cast<void>(log::SaveConfigToToml());
				}
			}
		}

		void DrawTelemetry()
		{
			const ui::Section section{ "section-telemetry", { .title = "Telemetry" } };
			if (!section)
				return;
			bool enabled = telemetry::pump::Enabled();
			if (ui::PickToggle({ "telemetry-enabled", { .label = "Emit telemetry" } }, enabled)) {
				telemetry::pump::SetEnabled(enabled);
				static_cast<void>(log::SaveConfigToToml());
			}
			if (ui::DrawButtonField({ "telemetry-dump", { .label = "Dump now" } }, "Dump"))
				telemetry::pump::RequestDump();
		}

		std::string DescribeSwapChain()
		{
			const auto* renderer = RE::BSGraphics::GetRendererData();
			auto* chain = renderer ? reinterpret_cast<IDXGISwapChain*>(renderer->renderWindow[0].swapChain) : nullptr;
			DXGI_SWAP_CHAIN_DESC desc{};
			if (!chain || FAILED(chain->GetDesc(&desc)))
				return "Unknown";
			// Our own chain shows the game an SDR, non-flip description.
			const auto& pipeline = render::TemporalPipeline::Get();
			const bool flip = pipeline.IsFrameGenerationProxyActive() || desc.SwapEffect >= DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
			return std::format("{} x {}, {}, {} {}", desc.BufferDesc.Width, desc.BufferDesc.Height,
				pipeline.IsHdrContainerActive() ? "HDR" : std::format("{}-bit", DirectX::BitsPerColor(desc.BufferDesc.Format)),
				pipeline.IsFrameGenerationPresenterActive() ? "D3D12" : "D3D11", flip ? "flip" : "blit");
		}

		void DrawDiagnostics()
		{
			const ui::Section section{ "section-diagnostics", { .title = "Diagnostics" } };
			if (!section)
				return;
			bool requested = render::frame_annotations::Requested();
			if (ui::PickToggle({ .id = "frame-annotations",
								   .look = { .label = "Frame annotations", .help = "Adds names to RenderDoc captures. Costs some CPU time." },
								   .restartPending = requested != render::frame_annotations::Installed() },
					requested))
				static_cast<void>(render::frame_annotations::SetRequested(requested));
			ui::DrawTextField({ "diagnostic-version", { .label = "Plugin version" } }, Plugin::VERSION.string("."));
			ui::DrawTextField({ "diagnostic-build", { .label = "Build" } }, CS_BUILD_DESCRIBE);
			// Each read opens the executable's version resource.
			static const auto gameVersion = REX::FModule::GetExecutingModule().GetFileVersion().string(".");
			ui::DrawTextField({ "diagnostic-game", { .label = "Game version" } }, gameVersion);
			ui::DrawTextField({ "diagnostic-swap-chain", { .label = "Swap chain" } }, DescribeSwapChain());
			ui::DrawTextField({ "diagnostic-adapter", { .label = "GPU adapter" } }, util::AdapterDescription(engine::GetDevice()));
		}
	}

	void Menu::DrawStartupLoading()
	{
		const ui::Section section{ "section-load-at-boot", { .title = "Load at Boot", .icon = "power" } };
		if (!section)
			return;
		ui::Text("Changes require a restart.", { .wrap = true });
		auto features = FeatureManager::Get().GetRegisteredFeatures();
		std::ranges::sort(features, {}, [](const Feature* a_feature) { return a_feature->GetDisplayName(); });
		for (const auto* feature : features) {
			if (!feature->IsInMenu())
				continue;
			const auto key = feature->GetConfigKey();
			bool load = feature_config::LoadsAtStartup(key);
			if (!ui::PickToggle({ .id = std::format("load-at-boot-{}", feature->GetName()),
									.look = { .label = feature->GetDisplayName() },
									.restartPending = _startupLoads.RequiresRestart(key, load) },
					load))
				continue;
			if (const auto saved = feature_config::UpdateFeatureLoad(key, load); !saved)
				L->warn("Failed to save boot state for {}: {}", feature->GetName(), saved.error);
		}
	}

	void Menu::DrawAdvanced()
	{
		if (const ui::Section section{ "section-configuration", { .title = "Configuration" } }; section) {
			if (ui::DrawButtonField({ "open-configuration-folder", { .label = "Configuration file location" } }, "Open"))
				OpenPath(feature_config::kConfigPath, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);
		}
		DrawStartupLoading();
		DrawShaderOwnership();
		DrawShaderBlocking();
		DrawShaderCache();
		DrawLogging();
		DrawTelemetry();
		DrawDiagnostics();
	}
}
