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
#include "Settings/FeatureConfig.h"
#include "Settings/LiveSettings.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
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

	void SaveShaderOwnership(const cs::feature_config::ShaderOwnershipConfig& a_config)
	{
		toml::table targets;
		for (const auto& target : cs::engine::GetShaderInjectionTargets())
			targets.insert(target.name, a_config.targets[target.id]);
		const auto saved = cs::feature_config::UpdateTopLevelSection(
			"shader_ownership", toml::table{ { "enable_shaders", a_config.enableShaders }, { "targets", std::move(targets) } });
		if (saved)
			cs::render::PostToFrame([config = a_config] { cs::FeatureManager::Get().ApplyShaderOwnership(config); });
		else
			L->warn("Failed to save shader ownership: {}", saved.error);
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

	void OpenFileLocation(dmui::Client& a_client, const std::filesystem::path& a_file)
	{
		std::error_code error;
		const auto absolute = std::filesystem::absolute(a_file, error);
		if (error) {
			L->warn(
				"Cannot make the folder action's file path absolute: {}",
				error.message());
			cs::Menu::ShowToast(
				"Could not prepare the file location; see log.",
				4.0,
				DMUI_STATUS_SEVERITY_ERROR);
			return;
		}

		const auto target = cs::util::PathToUtf8(absolute);

		std::uint32_t nativeError{};
		if (!a_client.OpenExternal({ .targetKind = DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT,
									   .target = target.c_str() },
				&nativeError)) {
			const auto result = a_client.LastResult();
			L->warn(
				"Cannot open the containing folder of '{}': {} (native error {})",
				target, DMUI_ResultToString(result), nativeError);
			cs::Menu::ShowToast(
				std::format("Could not open the folder: {}. See log.", DMUI_ResultToString(result)),
				4.0,
				DMUI_STATUS_SEVERITY_ERROR);
		}
	}
}

namespace cs
{
	void Menu::DrawShaderSettings(dmui::Client& a_client)
	{
		// Draw live ownership; the stored table may be invalid.
		const auto stored = feature_config::ParseShaderOwnership(feature_config::GetRoot());
		auto config = engine::GetShaderOwnershipConfig();
		if (!DrawSectionTable(a_client, { "section-shader-ownership", "Shader Ownership", "advanced-shader-ownership", "draw shader ownership table" }, [&] {
				// A comparison restores the ownership it started from.
				const dmui::DisabledScope disabled{ cs::settings::liveComparisonActive };
				if (!ui::DrawRow(a_client, "shader-ownership-status", "Use Custom Shaders", "", [&](auto&) {
						const dmui::DisabledScope readOnly{ !stored.valid };
						if (dmui::ui::Checkbox("##enable-shaders", &config.enableShaders))
							SaveShaderOwnership(config);
						return true;
					}))
					return false;

				for (const auto& target : engine::GetShaderInjectionTargets()) {
					if (!ui::DrawRow(a_client, target.name.data(), target.label.data(), "", [&](auto&) {
							const dmui::DisabledScope readOnly{ !stored.valid };
							if (dmui::ui::Checkbox("##enabled", &config.targets[target.id]))
								SaveShaderOwnership(config);
							return true;
						}))
						return false;
				}
				if (!stored.valid) {
					if (!ui::DrawRow(a_client, "shader-ownership-error", "Configuration error", "", dmui::RowPresentation::Layout::kFullSpan, [&](auto&) -> bool { return dmui::DrawStyledText(a_client, stored.error, { .tone = dmui::TextTone::kStatusError }); }))
						return false;
					return ui::DrawRow(a_client, "shader-ownership-restore", "Restore default ownership", "Replaces the invalid stored table.", [&](auto&) {
						if (dmui::ui::Button("Restore"))
							SaveShaderOwnership(feature_config::DefaultShaderOwnership());
						return true;
					});
				}
				return true;
			}))
			return;

		(void)DrawSectionTable(a_client, { "section-shader-cache", "Shader Cache", "advanced-shader-cache", "draw shader cache table" }, [&] {
			const auto cacheRoot = shader_cache::DefaultCacheRoot();
			if (!ui::DrawRow(a_client, "shader-cache-location", "Cache directory", "", [&](auto&) {
					return dmui::DrawStyledText(
						a_client,
						cacheRoot.string(),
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
							OpenFileLocation(a_client, identity);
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
						OpenFileLocation(a_client, feature_config::kConfigPath);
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
					const auto featureConfig =
						feature_config::GetFeature(feature->GetConfigKey());
					bool loadAtBoot = featureConfig &&
				                      featureConfig->get("load") &&
				                      featureConfig->get("load")->value_or(false);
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
