#include "Menu/Menu.h"

#include "BuildIdentity.h"
#include "Feature.h"
#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsLayout.h"
#include "Plugin.h"
#include "Render/Engine.h"
#include "Render/FrameAnnotations.h"
#include "Render/FrameDispatcher.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderReload.h"
#include "Settings/FeatureConfig.h"
#include "Settings/LiveSettings.h"
#include "Settings/SettingsRegistry.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "Utils/F4SEUserDirectory.h"
#include "Utils/PathUtf8.h"
#include "Utils/ShaderCache/CacheStorage.h"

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

	// Keys are the TOML level names; labels capitalize them.
	const auto kLogLevelOptions = [] {
		std::array<dmui::ChoiceOption<spdlog::level::level_enum>, spdlog::level::n_levels> options;
		for (std::size_t index = 0; index < options.size(); ++index) {
			const auto level = static_cast<spdlog::level::level_enum>(index);
			std::string key(cs::log::LevelToString(level));
			auto label = key;
			label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
			options[index] = { level, std::move(label), std::move(key) };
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
			cs::Menu::ShowToast(std::format("{} {}", label, on ? "on" : "off"), 2.5);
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
			ShowToast(std::format("Blocked: {}", name), 4.0);
		});
	}

	void Menu::DrawShaderBlocking()
	{
		const ui::Section section{ "section-shader-blocking", "Shader Blocking" };
		if (!section)
			return;
		dmui::ui::TextWrapped("Draws one shader as the game's own, to find what it covers. Page Up and Page Down step through the shaders in view. Never saved.");
		bool enabled = blocksShaders;
		const auto blocked = engine::GetBlockedShader();
		if (dmui::ui::Checkbox("Block shaders", &enabled)) {
			blocksShaders = enabled;
			render::PostToFrame([] { engine::BlockShader({}); });
		}
		if (!enabled)
			return;
		for (const auto& name : engine::GetActiveShaders()) {
			if (dmui::ui::Selectable(name.c_str(), name == blocked))
				render::PostToFrame([pick = name == blocked ? std::string{} : name] { engine::BlockShader(pick); });
		}
	}

	void Menu::DrawShaderSettings(dmui::Client& a_client)
	{
		auto config = engine::GetShaderOwnershipConfig();
		if (!DrawSectionTable(a_client, { "section-shader-ownership", "Shader Ownership", "advanced-shader-ownership", "draw shader ownership table" }, [&] {
				// A comparison restores the ownership it started from.
				const dmui::DisabledScope disabled{ cs::settings::liveComparisonActive };
				if (!ui::DrawRow(a_client, "shader-ownership-status", "Use Custom Shaders", "", [&](auto&) {
						if (dmui::ui::Checkbox("##enable-shaders", &config.enableShaders))
							SaveShaderOwnership(config, toml::table{ { "enable_shaders", config.enableShaders } });
						return true;
					}))
					return false;

				for (const auto& target : engine::GetShaderInjectionTargets()) {
					if (!ui::DrawRow(a_client, target.name.data(), target.label.data(), "", [&](auto&) {
							if (dmui::ui::Checkbox("##enabled", &config.targets[target.id]))
								SaveShaderOwnership(config, toml::table{ { "targets", toml::table{ { target.name, config.targets[target.id] } } } });
							return true;
						}))
						return false;
				}
				return true;
			}))
			return;

		DrawShaderBlocking();

		(void)DrawSectionTable(a_client, { "section-shader-cache", "Shader Cache", "advanced-shader-cache", "draw shader cache table" }, [&] {
			static const auto startup = settings::ParseCoreSection(settings::core::kShaderCache, feature_config::GetRoot(), "shader_cache");
			static auto edited = startup;
			const auto restartHint = [&](bool a_changed) {
				if (!a_changed)
					return true;
				dmui::ui::SameLine();
				return DrawRestartRequired(a_client, "draw shader cache restart status");
			};
			if (!ui::DrawRow(a_client, "background-compilation", "Play while shaders compile",
					"Continue, Load and New Game work at once. Shaders not yet compiled show the game's own look.", [&](auto&) {
						if (dmui::ui::Checkbox("##background-compilation", &edited.backgroundCompilation))
							SaveShaderCache("background_compilation", edited.backgroundCompilation);
						return restartHint(edited.backgroundCompilation != startup.backgroundCompilation);
					}))
				return false;
			if (!ui::DrawRow(a_client, "shader-cache-size", "Cache size limit",
					"The oldest shaders are deleted above this size.", [&](auto&) {
						constexpr auto range = settings::core::kShaderCache.EditRange(&settings::core::ShaderCache::maxSizeMb);
						(void)dmui::ui::SliderScalar("##shader-cache-size", &edited.maxSizeMb, &range.min, &range.max, "%u MiB", dmui::ui::SliderFlags::kAlwaysClamp);
						if (dmui::ui::IsItemDeactivatedAfterEdit())
							SaveShaderCache("max_size_mb", static_cast<std::int64_t>(edited.maxSizeMb));
						return restartHint(edited.maxSizeMb != startup.maxSizeMb);
					}))
				return false;

			if (!ui::DrawRow(a_client, "reload-shaders", "Reload shaders on save",
					"For shader authors. Edited files under Data\\Shaders replace the running shaders. Turns off when the game closes.", [&](auto&) {
						bool reload = engine::ReloadsShadersOnSave();
						if (dmui::ui::Checkbox("##reload-shaders", &reload))
							engine::SetReloadShadersOnSave(reload);
						return true;
					}))
				return false;

			const auto cacheRoot = shader_cache::DefaultCacheRoot();
			if (!ui::DrawRow(a_client, "shader-cache-location", "Cache directory", "", [&](auto&) {
					return dmui::DrawStyledText(
						a_client,
						util::PathToUtf8(cacheRoot),
						{ .wrapped = true });
				}))
				return false;

			return ui::DrawRow(a_client, "open-shader-cache", "Open cache folder",
				"Under MO2 this may be in Overwrite.", [&](auto&) {
					if (dmui::ui::Button("Open")) {
						const auto identity = cacheRoot / shader_cache::kIdentityFileName;
						std::error_code error;
						if (!std::filesystem::exists(identity, error) && !error) {
							ShowToast("The shader cache is not initialized. Restart to initialize it.", 4.0);
						} else {
							OpenPath(identity, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);
						}
					}
					return true;
				});
		});
	}

	void Menu::DrawAdvanced(dmui::Client& a_client)
	{
		if (!DrawSectionTable(a_client, { "section-configuration", "Configuration", "advanced-configuration", "draw configuration table" }, [&] {
				return ui::DrawRow(a_client, "open-configuration-folder", "Configuration file location", "", [&](auto&) {
					if (dmui::ui::Button("Open")) {
						OpenPath(feature_config::kConfigPath, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);
					}
					return true;
				});
			}))
			return;

		if (!DrawSectionTable(a_client, { "section-load-on-startup", "Load on startup", "advanced-startup-loading", "draw startup loading table", "Changes require a restart." }, [&] {
				auto features = FeatureManager::Get().GetRegisteredFeatures();
				std::ranges::sort(
					features,
					{},
					[](const Feature* a_feature) {
						return a_feature->GetDisplayName();
					});
				for (auto* feature : features) {
					if (!feature || !feature->IsInMenu())
						continue;
					bool loadAtBoot = feature_config::LoadsAtStartup(feature->GetConfigKey());
					const auto id =
						std::format("load-on-startup-{}", feature->GetName());
					const auto label = std::string(feature->GetDisplayName());
					if (!ui::DrawRow(a_client, id.c_str(), label.c_str(), "", [&](auto&) {
							if (dmui::ui::Checkbox("##load", &loadAtBoot)) {
								const auto result = feature_config::UpdateFeatureLoad(
									feature->GetConfigKey(), loadAtBoot);
								if (!result) {
									L->warn(
										"Failed to save boot state for {}: {}",
										feature->GetName(),
										result.error);
								}
							}
							if (_startupLoads.RequiresRestart(feature->GetConfigKey(), loadAtBoot)) {
								dmui::ui::SameLine();
								if (!DrawRestartRequired(a_client, "draw startup restart status"))
									return false;
							}
							return true;
						}))
						return false;
				}
				return true;
			}))
			return;

		DrawShaderSettings(a_client);

		if (const ui::Section section{ "section-logging", "Logging" }; section) {
			if (!CheckHostResult(a_client, ui::DrawTable(a_client, "advanced-logging", [&] {
					return ui::DrawRow(a_client, "global-log-level", "Global level", "", [&](auto&) {
						const auto selected =
							dmui::DrawChoice<spdlog::level::level_enum>(
								"global-log-level-choice",
								log::GlobalLevel(),
								std::span<const dmui::ChoiceOption<
									spdlog::level::level_enum>>{
									kLogLevelOptions });
						if (selected.changed) {
							log::SetGlobalLevel(*selected.selected);
							(void)log::SaveConfigToToml();
						}
						return true;
					}) && ui::DrawRow(a_client, "open-log-folder", "Log file location", "", [&](auto&) {
						if (dmui::ui::Button("Open"))
							OpenPath(util::F4SEUserDirectory() / std::format("{}.log", Plugin::NAME), DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);
						return true;
					});
				}),
					"draw global logging table"))
				return;

			static std::string loggerSearch;
			if (!a_client.DrawSearchInput(
					"advanced-logger-search",
					"Search logging channels...",
					loggerSearch)) {
				CheckHostResult(a_client, false, "draw logger search");
				return;
			}
			if (!CheckHostResult(a_client, ui::DrawTable(a_client, "advanced-log-channels", [&] {
					for (const auto& name : log::ListLoggers()) {
						if (!dmui::ContainsFolded(name, loggerSearch))
							continue;
						auto* logger = log::Get(name.c_str());
						const auto current =
							logger ? logger->level() : log::GlobalLevel();
						const auto id = "log-channel-" + name;
						if (!ui::DrawRow(a_client, id.c_str(), name.c_str(), "", [&](auto&) {
								const auto selected =
									dmui::DrawChoice<spdlog::level::level_enum>(
										"log-channel-level-choice",
										current,
										std::span<const dmui::ChoiceOption<
											spdlog::level::level_enum>>{
											kLogLevelOptions });
								if (selected.changed) {
									log::SetLevel(name.c_str(), *selected.selected);
									(void)log::SaveConfigToToml();
								}
								return true;
							}))
							return false;
					}
					return true;
				}),
					"draw log channels table"))
				return;
		}

		if (!DrawSectionTable(a_client, { "section-telemetry", "Telemetry", "advanced-telemetry", "draw telemetry table" }, [&] {
				if (!ui::DrawRow(a_client, "telemetry-enabled", "Emit telemetry", "", [&](auto&) {
						bool enabled = telemetry::pump::Enabled();
						if (dmui::ui::Checkbox("##enabled", &enabled)) {
							telemetry::pump::SetEnabled(enabled);
							(void)log::SaveConfigToToml();
						}
						return true;
					}))
					return false;
				return ui::DrawRow(a_client, "telemetry-dump", "Dump now", "", [&](auto&) {
					if (dmui::ui::Button("Dump"))
						telemetry::pump::RequestDump();
					return true;
				});
			}))
			return;

		(void)DrawSectionTable(a_client, { "section-diagnostics", "Diagnostics", "advanced-diagnostics", "draw diagnostics table" }, [&] {
			if (!ui::DrawRow(a_client, "frame-annotations", "Frame annotations",
					"Names engine passes and draws in GPU captures such as RenderDoc. Adds CPU cost.", [&](auto&) {
						bool requested = render::frame_annotations::Requested();
						if (dmui::ui::Checkbox("##frame-annotations", &requested))
							(void)render::frame_annotations::SetRequested(requested);
						if (render::frame_annotations::Requested() != render::frame_annotations::Installed()) {
							dmui::ui::SameLine();
							if (!DrawRestartRequired(a_client, "draw frame annotations restart status"))
								return false;
						}
						return true;
					}))
				return false;
			const std::array values{
				std::pair{ "Plugin version", Plugin::VERSION.string(".") },
				std::pair{ "Build", std::string(CS_BUILD_DESCRIBE) },
				std::pair{ "GPU adapter", util::AdapterDescription(engine::GetDevice()) }
			};
			for (std::size_t index = 0; index < values.size(); ++index) {
				const auto id = std::format("diagnostic-{}", index);
				if (!ui::DrawRow(a_client, id.c_str(), values[index].first, "", [&](auto&) {
						return dmui::DrawStyledText(
							a_client,
							values[index].second,
							{ .wrapped = true });
					}))
					return false;
			}
			return true;
		});
	}
}
