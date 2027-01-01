#include "Authoring/LightAuthoring.h"
#include "CSEditorSettings.h"
#include "CloudShadowsSettings.h"
#include "DynamicCubemapsSettings.h"
#include "Effects11Settings.h"
#include "ExtendedMaterialsSettings.h"
#include "FeatureState.h"
#include "FrameGenerationSettings.h"
#include "GrassLightingSettings.h"
#include "GrassOptimizationsSettings.h"
#include "HDRDisplaySettings.h"
#include "HairSpecularSettings.h"
#include "ImageBasedLightingSettings.h"
#include "LODBlendingSettings.h"
#include "LightLimitFixSettings.h"
#include "NativeAO.h"
#include "PathTracingSettings.h"
#include "PerformanceOverlaySettings.h"
#include "RealRainSettings.h"
#include "Render/TemporalRenderSettings.h"
#include "RenderDocSettings.h"
#include "ScreenSpaceGISettings.h"
#include "ScreenSpaceShadowsSettings.h"
#include "ScreenshotSettings.h"
#include "Settings/FeatureConfig.h"
#include "Settings/FeatureKeys.h"
#include "Settings/LiveSettings.h"
#include "Settings/PresetPictures.h"
#include "Settings/RowFields.h"
#include "Settings/SettingsRegistry.h"
#include "SkinSettings.h"
#include "SkySyncSettings.h"
#include "SkylightingSettings.h"
#include "SubsurfaceScatteringSettings.h"
#include "TerrainVariationSettings.h"
#include "TruePBRSettings.h"
#include "VanillaPBRSettings.h"
#include "WaterEffectsSettings.h"
#include "WetnessEffectsSettings.h"
#include "WindSettings.h"
#include "World/FormKey.h"

#include "Check.h"
#include <filesystem>
#include <fstream>

#include <algorithm>
#include <iostream>
#include <set>
#include <sstream>

void RunSkinMaterialTests();
void RunTruePbrTests(const std::filesystem::path& a_directory);

namespace
{

	using namespace cs::settings;
	using namespace cs::feature_config;

	// Entries whose rows merge, as the CS Editor keeps its records.
	void BindWeathers(KeyedSection& a_section)
	{
		a_section.Bind({ .path = { "features", "CSEditor", "weathers" },
			.entry = {
				ColorRow({ "ambient" }, true),
				NumberRow({ "density" }),
				IntegerRow({ "wind_speed" }, { 0, 255 }, { 0, 255 }),
				IntegerRow({ "transition" }, { 0, 255 }, { 0, 255 }),
				LinkRow({ "precipitation" }),
				LinkRow({ "visual_effect" }) },
			.entryName = cs::engine::NormalizeFormKey,
			.mergeRows = true });
	}

	Registry BuildFullRegistry()
	{
		using namespace cs::features;
		auto registry = BuildCoreRegistry();
		const std::array features{
			std::pair{ "ScreenSpaceGI", MakeSchemaView(ssgi_settings::kSchema) },
			std::pair{ "SubsurfaceScattering", MakeSchemaView(subsurface_scattering::kSchema) },
			std::pair{ "HairSpecular", MakeSchemaView(hair_specular::kSchema) },
			std::pair{ "Skin", MakeSchemaView(skin::kSchema) },
			std::pair{ "Skylighting", MakeSchemaView(skylighting::kSchema) },
			std::pair{ "LightLimitFix", MakeSchemaView(light_limit_fix::kSchema) },
			std::pair{ "VanillaPBR", MakeSchemaView(vanilla_pbr::kSchema) },
			std::pair{ "DynamicCubemaps", MakeSchemaView(dynamic_cubemaps::kSchema) },
			std::pair{ "ImageBasedLighting", MakeSchemaView(image_based_lighting::kSchema) },
			std::pair{ "WaterEffects", MakeSchemaView(water_effects::kSchema) },
			std::pair{ "WetnessEffects", MakeSchemaView(wetness_effects::kSchema) },
			std::pair{ "RealRain", MakeSchemaView(real_rain::kSchema) },
			std::pair{ "UnifiedWater", SchemaView{} },
			std::pair{ "ScreenSpaceShadows", MakeSchemaView(sss_settings::kSchema) },
			std::pair{ "TerrainShadows", SchemaView{} },
			std::pair{ "SkySync", MakeSchemaView(sky_sync::kSchema) },
			std::pair{ "VolumetricShadows", SchemaView{} },
			std::pair{ "CloudShadows", MakeSchemaView(cloud_shadows::kSchema) },
			std::pair{ "LODBlending", MakeSchemaView(lod_blending::kSchema) },
			std::pair{ "TerrainVariation", MakeSchemaView(terrain_variation::kSchema) },
			std::pair{ "TerrainBlending", SchemaView{} },
			std::pair{ "Wind", MakeSchemaView(wind::kSchema) },
			std::pair{ "GrassCollision", SchemaView{} },
			std::pair{ "GrassLighting", MakeSchemaView(grass_lighting::kSchema) },
			std::pair{ "GrassOptimizations", MakeSchemaView(grass_optimizations::kSchema) },
			std::pair{ "ExtendedMaterials", MakeSchemaView(extended_materials::kSchema) },
			std::pair{ "TruePBR", MakeSchemaView(true_pbr::kSchema) },
			std::pair{ "ShaderFixes", SchemaView{} },
			std::pair{ "PathTracing", MakeSchemaView(path_tracing::kSchema) },
			std::pair{ "Upscaling", MakeSchemaView(cs::render::temporal::kSchema) },
			std::pair{ "FrameGeneration", MakeSchemaView(frame_generation::kSchema) },
			std::pair{ "HDRDisplay", MakeSchemaView(hdr_display::kSchema) },
			std::pair{ "Effects11", MakeSchemaView(effects::kSchema) },
			std::pair{ "PerformanceOverlay", MakeSchemaView(performance_overlay::kSchema) },
			std::pair{ "RenderDoc", MakeSchemaView(renderdoc_settings::kSchema) },
			std::pair{ "Screenshot", MakeSchemaView(screenshot_settings::kSchema) },
			std::pair{ "RemoteControl", SchemaView{} },
			std::pair{ "CSEditor", MakeSchemaView(cs_editor::kSchema) }
		};
		CHECK(features.size() == kAllFeatureKeys.size());
		// Mirrors Feature::SupportsEnableToggle and DefaultEnabled.
		const auto enabledDefault = [](std::string_view a_key) -> std::optional<bool> {
			for (const auto optOut : { "LightLimitFix", "Upscaling", "FrameGeneration", "HDRDisplay", "PerformanceOverlay", "RenderDoc", "Screenshot", "CSEditor" }) {
				if (a_key == optOut)
					return std::nullopt;
			}
			return a_key != "ImageBasedLighting";
		};
		for (const auto& [key, schema] : features) {
			// Mirrors Feature::AlwaysLoaded.
			if (std::string_view(key) == "ShaderFixes")
				continue;
			cs::scene::Overrides overrides;
			overrides.Bind(key, std::string_view(key) == "ImageBasedLighting" ? MakeSchemaView(image_based_lighting::kSceneSchema) : schema);
			std::vector<KeyedSection*> sections(overrides.Sections().begin(), overrides.Sections().end());
			KeyedSection weathers;
			if (std::string_view(key) == "CSEditor") {
				BindWeathers(weathers);
				sections.push_back(&weathers);
			}
			AddFeatureSections(registry, key, schema, sections, enabledDefault(key));
		}
		return registry;
	}

	void WriteFile(const std::filesystem::path& a_path, std::string_view a_contents)
	{
		std::ofstream output(a_path, std::ios::binary | std::ios::trunc);
		output << a_contents;
	}

	std::string ReadFile(const std::filesystem::path& a_path)
	{
		std::ifstream input(a_path, std::ios::binary);
		return { std::istreambuf_iterator<char>{ input }, {} };
	}

	void TestRegistry(const Registry& a_registry)
	{
		std::set<std::vector<std::string>> paths;
		for (const auto& section : a_registry) {
			CHECK(paths.insert(section.path).second);
			for (const auto& field : section.fields) {
				auto settingPath = section.path;
				settingPath.push_back(field.key);
				CHECK(paths.insert(std::move(settingPath)).second);
				// A multi-line description would emit an uncommented line into the file.
				const auto& description = field.description.empty() ? section.description : field.description;
				CHECK(!description.empty() && description.find_first_of("\r\n") == std::string::npos);
				CHECK(!field.minimum || *field.minimum <= field.defaultValue);
				CHECK(!field.maximum || *field.maximum >= field.defaultValue);
				const auto parsed = toml::parse("value = " + FormatValue(field.defaultValue));
				CHECK(field.read(*parsed.get("value")) == field.defaultValue);
			}
		}
	}

	void TestDocument(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		const auto fresh = RenderDocument(a_registry, {});
		std::istringstream lines(fresh);
		for (std::string line; std::getline(lines, line);)
			CHECK(line.empty() || line.front() == '#' || line.front() == '[');
		CHECK(RenderDocument(a_registry, toml::parse(fresh)) == fresh);
		const auto ownership = ParseShaderOwnership(toml::parse("[shader_ownership.targets]\nimagespace = true\n"));
		CHECK(ownership.valid && ownership.config.targets[cs::engine::ShaderInjectionTarget::kImageSpace]);
		const auto defaults = ParseShaderOwnership({});
		for (const auto& target : cs::engine::GetShaderInjectionTargets())
			CHECK(defaults.config.targets[target.id]);

		CHECK(InitializeAt(a_path, a_registry).error.empty());
		CHECK(ReadFile(a_path) == fresh);

		WriteFile(a_path,
			"[features.ScreenSpaceShadows]\nload = true\n"
			"[features.ScreenSpaceShadows.settings]\nSurfaceThickness = 0.03\ncustom = 1\n"
			"[features.RetiredFeature]\nload = true\n"
			"[features.RetiredFeature.settings]\nenabled = true\ncustom = 'preserved'\n"
			"[unknown]\nvalue = 'kept'\n");
		CHECK(InitializeAt(a_path, a_registry).error.empty());
		const auto refreshed = ReadFile(a_path);
		CHECK(RenderDocument(a_registry, toml::parse(refreshed)) == refreshed);

		constexpr std::array path{
			std::string_view("features"), std::string_view("ScreenSpaceShadows"), std::string_view("settings")
		};
		CHECK(UpdateOwnedSettings(path, toml::parse("ShadowContrast = 2.0\n")));
		auto root = LoadFile(a_path).table;
		CHECK(root["features"]["ScreenSpaceShadows"]["load"].value<bool>() == true);
		CHECK(root["features"]["ScreenSpaceShadows"]["settings"]["ShadowContrast"].value<double>() == 2.0);
		CHECK(!root["features"]["ScreenSpaceShadows"]["settings"]["custom"]);
		CHECK(!root["unknown"]);
		CHECK(!root["features"]["RetiredFeature"]);
		const auto activeFeature = GetFeature("ScreenSpaceShadows");
		CHECK(activeFeature && ParseActivation(*activeFeature));

		CHECK(UpdateOwnedSettings(path, {}));
		const auto reset = ReadFile(a_path);
		CHECK(reset.find("# SurfaceThickness = 0.02\n") != std::string::npos);
		CHECK(reset.find("# ShadowContrast = 1.0\n") != std::string::npos);
		// The activation fields share a section; writing one must not drop the other.
		const auto writeActivation = [&](std::string_view a_feature, std::string_view a_field, bool a_value) {
			const std::array sectionPath{ std::string_view("features"), a_feature };
			return static_cast<bool>(UpdateOwnedSettings(sectionPath, toml::table{ { a_field, a_value } }, SectionWrite::kMerge));
		};
		CHECK(reset.find("# enabled = true\n") != std::string::npos);
		CHECK(writeActivation("ScreenSpaceShadows", "enabled", false));
		CHECK(writeActivation("ImageBasedLighting", "enabled", true));
		auto activation = LoadFile(a_path).table;
		CHECK(activation["features"]["ScreenSpaceShadows"]["load"].value<bool>() == true);
		CHECK(activation["features"]["ScreenSpaceShadows"]["enabled"].value<bool>() == false);
		CHECK(activation["features"]["ImageBasedLighting"]["enabled"].value<bool>() == true);
		CHECK(writeActivation("ScreenSpaceShadows", "load", false));
		activation = LoadFile(a_path).table;
		CHECK(!activation["features"]["ScreenSpaceShadows"].as_table()->contains("load"));
		CHECK(activation["features"]["ScreenSpaceShadows"]["enabled"].value<bool>() == false);
		CHECK(writeActivation("ScreenSpaceShadows", "enabled", true));
		activation = LoadFile(a_path).table;
		CHECK(!activation["features"]["ScreenSpaceShadows"].as_table()->contains("enabled"));
		CHECK(!activation["features"]["Upscaling"].as_table()->contains("enabled"));

		// Open-map weather tables are the one unowned section that must survive.
		WriteFile(a_path,
			"[features.ImageBasedLighting.weather]\nClear = { SkyIBLScale = 2.0 }\nFoggy = { SkyIBLScale = 5.0 }\n"
			"[features.ShaderFixes]\nload = false\n[features.MotionVectorFixes]\nload = false\nenabled = false\n");
		const auto old = InitializeAt(a_path, a_registry);
		CHECK(old.error.empty() && old.warnings.empty());
		const auto rewritten = LoadFile(a_path).table;
		CHECK(!rewritten["features"]["ShaderFixes"] && !rewritten["features"]["MotionVectorFixes"]);
		const auto weather = rewritten["features"]["ImageBasedLighting"]["weather"];
		CHECK(weather["Clear"]["SkyIBLScale"].value<double>() == 2.0 && weather["Foggy"]["SkyIBLScale"].value<double>() == 5.0);

		// A value where an owned table belongs must still render a parseable document.
		const auto blocked = RenderDocument(a_registry, toml::parse("[features.ScreenSpaceShadows]\nsettings = false\n"));
		CHECK(RenderDocument(a_registry, toml::parse(blocked)) == blocked);
		CHECK(RenderDocument(a_registry, toml::parse("[features.DynamicCubemaps.settings]\nengine_cube_size = '4096'\n")) == fresh);

		// Wider-range saves load clamped; bad values are rejected untouched.
		namespace sss = cs::features::sss_settings;
		sss::Settings tuned;
		std::string error;
		CHECK(Parse(sss::kSchema, toml::parse("[settings]\nSurfaceThickness = 9\nShadowContrast = -3\n"), tuned, error));
		CHECK(tuned.SurfaceThickness == 0.05f && tuned.ShadowContrast == 0.0f);
		for (const auto document : { "[settings]\nSurfaceThickness = nan\n", "[settings]\nShadowContrast = 'high'\n" }) {
			auto candidate = tuned;
			CHECK(!Parse(sss::kSchema, toml::parse(document), candidate, error));
			CHECK(!error.empty());
			CHECK(candidate.SurfaceThickness == tuned.SurfaceThickness && candidate.ShadowContrast == tuned.ShadowContrast);
		}
	}

	// Editor overrides round-trip through TOML into a fresh registry.
	void TestSceneOverrides(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		namespace ibl = cs::features::image_based_lighting;
		using Binding = LiveSettings<ibl::kSchema, ibl::kSceneSchema>;
		using cs::scene::Layer;
		const auto open = [&](Binding& a_binding) {
			CHECK(InitializeAt(a_path, a_registry).error.empty());
			a_binding.section = { "features", "ImageBasedLighting", "settings" };
			a_binding.overrides.Bind("ImageBasedLighting", a_binding.SceneSchema());
			const auto root = GetRoot();
			const auto& feature = *root["features"]["ImageBasedLighting"].as_table();
			std::string error;
			CHECK(a_binding.Configure(feature, error));
			std::vector<std::string> warnings;
			for (auto* section : a_binding.overrides.Sections())
				section->Configure(feature, warnings);
			return warnings.size();
		};
		// A bad value, key or entry drops alone instead of failing the feature.
		WriteFile(a_path, R"([features.ImageBasedLighting.weather]
"0x1~Fallout4.esm" = { __enabled = true, SkyIBLScale = 2, EnvIBLScale = 'high', SkyIBLScal = 2.0 }
"0x2~Fallout4.esm" = 1
Clear = { __enabled = true, SkyIBLScale = 4.0 }
"0x3~Fallout4.esm" = { __enabled = true, EnableIBL = false, DALCMode = 1 }
[features.ImageBasedLighting.scene]
night = { __enabled = true, FogAmount = 1.0, DALCAmount = 0.0 }
interior = { __enabled = true, SkyIBLScale = 5.0 }
"0x4~Fallout4.esm" = { __enabled = true, __transition = 3.0, FogAmount = 0.5 }
"0x4~Fallout4.esm@night" = { __enabled = true, FogAmount = 0.75 }
"0x5~Fallout4.esm@night" = { __enabled = true, DALCMode = 1 }
)");
		CHECK(InitializeAt(a_path, a_registry).warnings.size() == 3);
		Binding binding;
		CHECK(open(binding) == 2);

		// The scene shows in Get() alone; the player's value is what saves.
		const auto apply = [&](const cs::scene::State& a_state) {
			binding.ApplyScene(binding.overrides.Resolve(a_state, binding.SceneBase()).values);
		};
		cs::scene::State state{ .active = true, .weather = "0x1~fallout4.esm", .previousWeather = "0x3~fallout4.esm", .weatherPct = 0.25f, .periods = { 0, 0, 1 } };
		apply(state);
		CHECK(binding.Get().SkyIBLScale == 1.25f && !binding.Get().EnableIBL && binding.Get().DALCMode == 1);
		// Only a place holds its own transition length.
		const cs::scene::State place{ .active = true, .periods = { 0, 0, 1 }, .locations = { "0x4~fallout4.esm" } };
		const auto located = binding.overrides.Resolve(place, binding.SceneBase()).located;
		CHECK(located.size() == 1 && located.at("FogAmount") == 3.0f);
		std::string error;
		// A copy keeps what the target holds and skips what it cannot take.
		const auto dusk = binding.overrides.Merge(Layer::kTimeOfDay, "night", Layer::kTimeOfDay, "dusk");
		CHECK(dusk && *dusk == toml::parse("__enabled = true\nFogAmount = 1.0\nDALCAmount = 0.0\n"));
		const auto indoors = binding.overrides.Merge(Layer::kLocation, "0x4~fallout4.esm", Layer::kInterior, "interior");
		CHECK(indoors && *indoors == toml::parse("__enabled = true\nSkyIBLScale = 5.0\nFogAmount = 0.5\n"));
		CHECK(!binding.overrides.Merge(Layer::kWeather, "0x3~fallout4.esm", Layer::kTimeOfDay, "dusk"));
		const auto timed = toml::parse("__transition = 3.0\n");
		CHECK(!binding.overrides.Set(Layer::kInterior, "interior", &timed, error));
		auto prepared = binding.Prepare(toml::parse("SkyIBLScale = 3.0"), Scope::kAll, Persist::kNow, error);
		CHECK(prepared.has_value());
		CHECK(ApplyPreparedLiveSettings(std::span{ &*prepared, 1 }));
		state.weatherPct = 1.0f;
		apply(state);
		CHECK(binding.Get().SkyIBLScale == 2.0f && binding.Get().EnableIBL);
		CHECK(binding.Snapshot()["SkyIBLScale"].value<double>() == 3.0);
		CHECK(binding.Save());
		CHECK(LoadFile(a_path).table["features"]["ImageBasedLighting"]["settings"]["SkyIBLScale"].value<double>() == 3.0);

		const auto entry = toml::parse("__enabled = true\nEnvIBLScale = 0.5\n");
		CHECK(binding.overrides.Set(Layer::kWeather, "0x2A~DLCCoast.esm", &entry, error));
		const auto invalid = toml::parse("DisableInLoadingScreen = false\n");
		CHECK(!binding.overrides.Set(Layer::kWeather, "0x2a~dlccoast.esm", &invalid, error));
		const auto disabled = toml::parse("__enabled = false\nSkyIBLScale = 3.0\n");
		CHECK(binding.overrides.Set(Layer::kWeather, "0x1~fallout4.esm", &disabled, error));
		CHECK(!binding.overrides.IsEnabled(Layer::kWeather, "0x1~fallout4.esm"));
		CHECK(binding.overrides.Save(Layer::kWeather));
		CHECK(binding.overrides.Set(Layer::kInterior, "interior", nullptr, error));
		CHECK(binding.overrides.Save(Layer::kInterior));
		Binding reloaded;
		CHECK(open(reloaded) == 0);
		for (const auto key : { "0x1~fallout4.esm", "0x3~fallout4.esm", "0x2a~dlccoast.esm" })
			CHECK(reloaded.overrides.Get(Layer::kWeather, key) == binding.overrides.Get(Layer::kWeather, key));
		CHECK(reloaded.overrides.Keys(Layer::kLocation) == binding.overrides.Keys(Layer::kLocation) && reloaded.overrides.Keys(Layer::kLocation).size() == 2);
		CHECK(reloaded.overrides.IsEnabled(Layer::kTimeOfDay, "night") && reloaded.overrides.Keys(Layer::kInterior).empty());
	}

	void TestInvalidDocument(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		const std::string invalid = "[features.ScreenSpaceShadows\nload = true\n";
		WriteFile(a_path, invalid);
		const auto loaded = InitializeAt(a_path, a_registry);
		CHECK(loaded.status == FileLoadStatus::kParseError);
		CHECK(!ParseActivation(*loaded.root["features"]["ScreenSpaceShadows"].as_table()));
		constexpr std::array path{ std::string_view("logging") };
		CHECK(!UpdateOwnedSettings(path, toml::parse("level = 'debug'")));
		CHECK(ReadFile(a_path) == invalid);
	}

	// Writes merge onto the file and refuse a broken one.
	void TestNativeAO()
	{
		cs::features::ssgi::NativeAOControl policy;
		for (bool toggle : { false, true }) {
			for (bool active : { false, true }) {
				bool applied = toggle, running = active;
				policy.Update(applied, running, true, false);
				CHECK(applied == toggle && running == active);
				policy.Update(applied, running, true, true);
				CHECK(!applied && running);
				// Native DrawModel can set both flags again during the next frame.
				applied = running = true;
				policy.Update(applied, running, false, true);
				CHECK(!applied && !running);
				policy.Update(applied, running, true, false);
				CHECK(applied == toggle && running == active);
				applied = !toggle;
				running = !active;
				policy.Update(applied, running, true, false);
				CHECK(applied != toggle && running != active);
			}
		}
	}

	void TestEffectPasses()
	{
		namespace effects = cs::features::effects;
		LiveSettings<effects::kSchema> live;
		std::string error;
		CHECK(live.Configure(toml::parse("[settings]\npreset = 'Test'\n"), error));
		const auto check = [&](bool scene, bool post) {
			CHECK(live.Get().preset == "Test");
			CHECK(live.Get().UsesScene() == scene && live.Get().UsesPost() == post);
		};
		const auto change = [&](const char* text) {
			auto prepared = live.Prepare(toml::parse(text), Scope::kImmediate, Persist::kNo, error);
			CHECK(prepared.has_value());
			if (prepared) {
				std::array values{ std::move(*prepared) };
				CHECK(ApplyPreparedLiveSettings(values));
			}
		};
		check(true, true);
		change("render_passes = 'Post-processing only'");
		check(false, true);
		change("render_passes = 'Scene only'");
		check(true, false);
		CHECK(!live.Prepare(toml::parse("render_passes = 'unknown'"), Scope::kImmediate, Persist::kNo, error));
		check(true, false);
		change("render_passes = 'All'");
		check(true, true);
	}

	void TestFeatureSwitch()
	{
		using Mode = cs::FeatureSwitch::Mode;
		for (bool dependencyOnly : { false, true }) {
			for (bool saved : { false, true }) {
				for (bool suspended : { false, true }) {
					cs::FeatureSwitch state{ Mode::User, dependencyOnly, suspended };
					const bool editable = !dependencyOnly && !suspended;
					CHECK(state.Editable() == editable);
					CHECK(state.Effective(saved) == (editable && saved));
					for (auto mode : { Mode::On, Mode::Off }) {
						state.mode = mode;
						CHECK(!state.Editable());
						CHECK(state.Effective(saved) == (!suspended && mode == Mode::On));
						state.mode = Mode::User;
						CHECK(state.Editable() == editable);
						CHECK(state.Effective(saved) == (editable && saved));
					}
				}
			}
		}
	}

	void TestExternalEdits(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		CHECK(InitializeAt(a_path, a_registry).error.empty());
		WriteFile(a_path, "[features.ScreenSpaceShadows]\nload = true\n[logging]\nlevel = 'debug'\n");
		constexpr std::array path{ std::string_view("preset") };
		CHECK(UpdateOwnedSettings(path, toml::parse("enabled = ['u:user']\n")));
		const auto merged = LoadFile(a_path).table;
		CHECK(merged["features"]["ScreenSpaceShadows"]["load"].value<bool>() == true);
		CHECK(merged["logging"]["level"].value<std::string>() == "debug");
		CHECK(merged["preset"]["enabled"][0].value<std::string>() == "u:user");

		const std::string broken = "[preset\nactive = 'x'\n";
		WriteFile(a_path, broken);
		CHECK(!UpdateOwnedSettings(path, toml::parse("enabled = ['u:other']\n")));
		CHECK(ReadFile(a_path) == broken);
	}

	// Two preset files under the player's values, through a save and a restart.
	void TestPresetStack(const Registry& a_registry, const std::filesystem::path& a_directory)
	{
		namespace ibl = cs::features::image_based_lighting;
		using Binding = LiveSettings<ibl::kSchema, ibl::kSceneSchema>;
		using cs::scene::Layer;
		std::filesystem::create_directories(a_directory);
		const auto file = a_directory / "settings.toml";
		// An older file: every value flat, one bad, one feature gone.
		WriteFile(a_directory / "Old.toml", R"([meta]
name = "Old"
schema_version = 1
created_by = "FO4CommunityShaders"
[features.ImageBasedLighting]
enabled = true
SkyIBLScale = 2.0
EnvIBLScale = 'high'
FogAmount = 0.25
[features.RetiredFeature]
enabled = true
[features.MotionVectorFixes]
enabled = true
)");
		WriteFile(a_directory / "New.toml", R"([meta]
schema_version = 1
version = "2.1.0"
tags = ["bright"]
[features.ImageBasedLighting]
SkyIBLScale = 5.0
[features.ImageBasedLighting.weather]
"0x1~Fallout4.esm" = { __enabled = true, SkyIBLScale = 6.0 }
"0x2~Fallout4.esm" = { __enabled = true, SkyIBLScale = 7.0 }
)");
		WriteFile(file, "[features.ImageBasedLighting.settings]\nFogAmount = 0.5\n");
		CHECK(InitializeAt(file, a_registry).error.empty());
		const auto oldPreset = cs::ReadPreset(a_directory / "Old.toml", false);
		const auto newPreset = cs::ReadPreset(a_directory / "New.toml", false);
		CHECK(oldPreset.error.empty() && oldPreset.warnings.size() == 2 && oldPreset.identity == "u:old");
		CHECK(newPreset.error.empty() && newPreset.manifest.version == "2.1.0" && newPreset.manifest.tags.size() == 1);
		CHECK(Compare(oldPreset.layer, newPreset.layer).settings == 1);
		CHECK(CompareEdits(oldPreset.layer).settings == 1);

		const auto open = [&](Binding& a_binding, const std::vector<const cs::Preset*>& a_stack) {
			CHECK(InitializeAt(file, a_registry).error.empty());
			SetBase(cs::StackPresets(a_stack));
			const auto base = GetBaseFeature("ImageBasedLighting").value_or(toml::table{});
			const auto feature = *GetFeature("ImageBasedLighting");
			a_binding.section = { "features", "ImageBasedLighting", "settings" };
			a_binding.overrides.Bind("ImageBasedLighting", a_binding.SceneSchema());
			a_binding.SetBase(base);
			std::string error;
			CHECK(a_binding.Configure(feature, error));
			std::vector<std::string> warnings;
			for (auto* section : a_binding.overrides.Sections())
				section->Configure(feature, warnings, base);
			CHECK(warnings.empty());
		};
		const auto stored = [&] { return LoadFile(file).table["features"]["ImageBasedLighting"]["settings"]["SkyIBLScale"].value<double>(); };
		{
			Binding binding;
			open(binding, { &newPreset, &oldPreset });
			CHECK(binding.Get().SkyIBLScale == 2.0f);
		}
		{
			Binding binding;
			open(binding, { &oldPreset, &newPreset });
			CHECK(binding.Get().SkyIBLScale == 5.0f && binding.Get().FogAmount == 0.5f);
			CHECK(binding.Save());
			CHECK(!stored());
			// Back to the feature's default is a change over a preset.
			std::string error;
			auto prepared = binding.Prepare(toml::table{ { "SkyIBLScale", ibl::Settings{}.SkyIBLScale } }, Scope::kAll, Persist::kNow, error);
			CHECK(prepared.has_value() && ApplyPreparedLiveSettings(std::span{ &*prepared, 1 }));
			CHECK(stored() == ibl::Settings{}.SkyIBLScale);
			const auto entry = toml::parse("__enabled = false\n");
			CHECK(binding.overrides.Set(Layer::kWeather, "0x1~fallout4.esm", &entry, error));
			CHECK(binding.overrides.Save(Layer::kWeather));
		}
		{
			Binding binding;
			open(binding, { &oldPreset, &newPreset });
			CHECK(binding.Get().SkyIBLScale == ibl::Settings{}.SkyIBLScale && binding.Modified());
			CHECK(!binding.overrides.IsEnabled(Layer::kWeather, "0x1~fallout4.esm") && binding.overrides.IsEnabled(Layer::kWeather, "0x2~fallout4.esm"));
			CHECK(!LoadFile(file).table["features"]["ImageBasedLighting"]["weather"].as_table()->contains("0x2~fallout4.esm"));
			CHECK(DropEdits(newPreset.layer));
			CHECK(!stored() && GetFeature("ImageBasedLighting")->at_path("settings.FogAmount").value<double>() == 0.5);
		}
		{
			// An undone first edit is unset again, and the load flag stays.
			Binding binding;
			open(binding, { &oldPreset, &newPreset });
			const auto before = *GetFeature("ImageBasedLighting");
			std::string error;
			auto prepared = binding.Prepare(toml::table{ { "SkyIBLScale", 3.0 } }, Scope::kAll, Persist::kNow, error);
			CHECK(prepared.has_value() && ApplyPreparedLiveSettings(std::span{ &*prepared, 1 }));
			const auto entry = toml::parse("__enabled = true\nSkyIBLScale = 4.0\n");
			CHECK(binding.overrides.Set(Layer::kInterior, cs::scene::kInteriorKey, &entry, error));
			CHECK(binding.overrides.Save(Layer::kInterior));
			CHECK(stored() == 3.0 && *GetFeature("ImageBasedLighting") != before);
			CHECK(UpdateFeatureLoad("ImageBasedLighting", true));
			CHECK(RestoreFeature("ImageBasedLighting", before));
			CHECK(LoadsAtStartup("ImageBasedLighting"));
			auto after = *GetFeature("ImageBasedLighting");
			after.erase("load");
			CHECK(!stored() && after == before);
		}
		{
			// Only what the whole stack gives anyway stops being the player's.
			WriteFile(file, R"([features.ImageBasedLighting.settings]
SkyIBLScale = 2.0
FogAmount = 0.25
[features.ImageBasedLighting.weather]
"0x1~FALLOUT4.esm" = { __enabled = true, SkyIBLScale = 6.0 }
"0x2~FALLOUT4.esm" = { __enabled = true, SkyIBLScale = 3.0 }
)");
			Binding binding;
			open(binding, { &oldPreset, &newPreset });
			CHECK(CompareEdits(newPreset.layer).settings == 2);
			CHECK(DropBaseEdits());
			const auto feature = *GetFeature("ImageBasedLighting");
			CHECK(stored() == 2.0 && !feature["settings"]["FogAmount"]);
			CHECK(!feature["weather"]["0x1~fallout4.esm"] && feature["weather"]["0x2~fallout4.esm"]);
		}
		// An export reads back as what the stack gave.
		const auto stack = cs::StackPresets({ &oldPreset, &newPreset });
		WriteFile(a_directory / "Copy.toml", cs::WritePreset("Copy", newPreset.manifest, stack));
		const auto copy = cs::ReadPreset(a_directory / "Copy.toml", false);
		CHECK(copy.error.empty() && copy.warnings.empty() && copy.layer == stack && copy.manifest.version == "2.1.0");
	}

	// Names that leave the preset's folder load nothing; an export keeps pictures.
	void TestPresetPictures(const std::filesystem::path& a_directory)
	{
		std::filesystem::create_directories(a_directory / "Art" / "old");
		std::filesystem::create_directories(a_directory / "picked");
		const auto path = a_directory / "Art.toml";
		const auto folder = a_directory / "Art";
		WriteFile(path, R"([meta]
schema_version = 1
logo = "../picked/new.png"
cover = "old/poster.JPG"
screenshots = ["C:/a.png", "/a.png", "old/../../a.png", "Art.toml", "first.png", "second.png"]
)");
		WriteFile(folder / "old/poster.JPG", "poster");
		WriteFile(folder / "first.png", "first");
		WriteFile(folder / "second.png", "second");
		WriteFile(folder / "notes.txt", "mine");
		WriteFile(a_directory / "picked/new.png", "new");
		const auto preset = cs::ReadPreset(path, false);
		CHECK(preset.error.empty() && preset.warnings.size() == 5);
		CHECK(preset.manifest.logo.empty() && preset.manifest.screenshots.size() == 2);

		const auto save = [&](const cs::PresetManifest& a_old, const cs::PictureFiles& a_files) {
			auto manifest = a_old;
			std::string error;
			CHECK(cs::SavePictures(path, a_files, manifest, error));
			WriteFile(path, cs::WritePreset("Art", manifest, {}));
			CHECK(cs::RemovePictures(path, a_old, manifest).empty());
			return cs::ReadPreset(path, false).manifest;
		};
		auto files = cs::FindPictures(path, preset.manifest);
		files[cs::kLogo] = { a_directory / "picked/new.png" };
		const auto saved = save(preset.manifest, files);
		CHECK(saved.logo == "logo.png" && saved.cover == "cover.jpg");
		CHECK(ReadFile(folder / "logo.png") == "new" && ReadFile(folder / "cover.jpg") == "poster");
		CHECK(!std::filesystem::exists(folder / "old") && !std::filesystem::exists(folder / "first.png"));

		// Nothing new keeps the files; swapped ones do not overwrite each other.
		files = cs::FindPictures(path, saved);
		CHECK(save(saved, files).screenshots == saved.screenshots);
		std::ranges::reverse(files[cs::kScreenshots]);
		files[cs::kCover].clear();
		const auto swapped = save(saved, files);
		CHECK(ReadFile(folder / "screenshot1.png") == "second" && ReadFile(folder / "screenshot2.png") == "first");
		CHECK(swapped.cover.empty() && !std::filesystem::exists(folder / "cover.jpg"));

		// A file that cannot be copied leaves the saved ones alone.
		files[cs::kLogo] = { a_directory / "gone.png" };
		auto failed = swapped;
		std::string error;
		CHECK(!cs::SavePictures(path, files, failed, error) && !error.empty());
		CHECK(ReadFile(folder / "logo.png") == "new" && ReadFile(folder / "screenshot1.png") == "second");

		CHECK(cs::RemovePictures(path, swapped, {}).empty());
		CHECK(ReadFile(folder / "notes.txt") == "mine" && std::ranges::distance(std::filesystem::directory_iterator(folder)) == 1);
	}

	// A record's rows merge: presets under the player, each row on its own.
	void TestMergedRows(const Registry& a_registry, const std::filesystem::path& a_directory)
	{
		constexpr std::string_view kShared = "0x1~fallout4.esm";
		const auto file = a_directory / "merged.toml";
		WriteFile(a_directory / "Fog.toml", R"([meta]
schema_version = 1
[features.CSEditor.weathers."0x1~Fallout4.esm"]
transition = 100
wind_speed = 40
[features.CSEditor.weathers."0x2~DLCCoast.esm"]
__enabled = false
precipitation = "0x9~DLCNukaWorld.esm"
)");
		WriteFile(a_directory / "Wind.toml", R"([meta]
schema_version = 1
[features.CSEditor.weathers."0x1~Fallout4.esm"]
wind_speed = 80
visual_effect = "0x07~OTHER.esp"
ambient = ["#8DA0B1", "#9fb4c6", "#8A7C6E", "#1A2230", "#5B6472", "#97AABC", "#94938F", "#4A4C55"]
density = 2.5
)");
		WriteFile(file, R"([features.CSEditor.weathers."0x1~FALLOUT4.esm"]
transition = 250
wind_speed = 80
)");
		CHECK(InitializeAt(file, a_registry).warnings.empty());
		const auto fog = cs::ReadPreset(a_directory / "Fog.toml", false);
		const auto wind = cs::ReadPreset(a_directory / "Wind.toml", false);
		CHECK(fog.error.empty() && fog.warnings.empty() && wind.error.empty() && wind.warnings.empty());
		CHECK(Compare(fog.layer, wind.layer).settings == 1);
		CHECK(CompareEdits(wind.layer).settings == 0 && CompareEdits(fog.layer).settings == 2);

		// Rows read back canonical; a malformed one drops alone.
		const auto text = ParseColor("#9FB4C6");
		CHECK(text == 0xC6B49Fu && FormatColor(0xFF000000 | *text) == "#9FB4C6");
		CHECK(wind.layer.at_path("features.CSEditor.weathers")["0x1~fallout4.esm"]["ambient"][1].value<std::string>() == "#9FB4C6");
		auto invalid = toml::parse("[features.CSEditor.weathers.\"0x3~Fallout4.esm\"]\nwind_speed = 300\nambient = [\"#8DA0B1\"]\nprecipitation = \"Rain\"\ndensity = \"high\"\n");
		std::vector<std::string> dropped;
		const auto valid = ReadLayer(std::move(invalid), dropped);
		const toml::table clamped{ { "wind_speed", 255 } };
		CHECK(dropped.size() == 3 && valid.at_path("features.CSEditor.weathers")["0x3~fallout4.esm"].ref<toml::table>() == clamped);

		KeyedSection weathers;
		BindWeathers(weathers);
		const auto load = [&](const std::vector<const cs::Preset*>& a_stack) {
			SetBase(cs::StackPresets(a_stack));
			std::vector<std::string> warnings;
			weathers.Configure(*GetFeature("CSEditor"), warnings, GetBaseFeature("CSEditor").value_or(toml::table{}));
			CHECK(warnings.empty());
		};
		const auto row = [&](std::string_view a_key, std::string_view a_row) {
			const auto entry = weathers.Get(a_key);
			return entry ? (*entry)[a_row].value<double>() : std::nullopt;
		};
		const auto enabled = [&](std::string_view a_key) { return KeyedSection::IsEnabled(*weathers.Read()->find(a_key)->second); };
		const auto edit = [&](std::string_view a_key, const auto& a_change) {
			auto entry = weathers.Get(a_key).value_or(toml::table{});
			a_change(entry);
			std::string error;
			CHECK(weathers.Set(a_key, &entry, error) && weathers.Save());
		};

		load({ &wind, &fog });
		CHECK(row(kShared, "wind_speed") == 80.0);
		load({ &fog, &wind });
		CHECK(DropBaseEdits());
		load({ &fog, &wind });
		CHECK(row(kShared, "transition") == 250.0 && row(kShared, "wind_speed") == 80.0);
		CHECK(weathers.IsOwn(kShared, "transition") && !weathers.IsOwn(kShared, "wind_speed"));
		const auto written = ReadFile(file);
		CHECK(written.contains("\n[features.CSEditor.weathers.'0x1~fallout4.esm']\ntransition = 250\n") && !written.contains("wind_speed"));

		// Presets off: the player's row stays alone and still applies.
		load({});
		CHECK(!row(kShared, "wind_speed") && row(kShared, "transition") == 250.0 && weathers.HasEnabled());
		load({ &fog, &wind });

		// An own row follows the preset's switch until the player sets it.
		edit("0x2~dlccoast.esm", [](toml::table& a_entry) { a_entry.insert("wind_speed", 9); });
		CHECK(!enabled("0x2~dlccoast.esm"));
		const auto before = *GetFeature("CSEditor");
		edit(kShared, [](toml::table& a_entry) { a_entry.insert_or_assign("__enabled", false); a_entry.erase("transition"); });
		CHECK(!enabled(kShared));
		CHECK(row(kShared, "transition") == 100.0 && !weathers.IsOwn(kShared, "transition"));

		CHECK(RestoreFeature("CSEditor", before));
		load({ &fog, &wind });
		CHECK(enabled(kShared) && row(kShared, "transition") == 250.0);
		CHECK(row("0x2~dlccoast.esm", "wind_speed") == 9.0);

		// An export holds the whole result and names the plugins it needs.
		const toml::table features{ { "CSEditor", toml::table{ { "weathers", weathers.Snapshot() } } } };
		cs::PresetManifest manifest{ .requiredPlugins = { "Fallout4.esm" } };
		cs::AddRequiredPlugins(manifest, features);
		std::ranges::sort(manifest.requiredPlugins);
		const StringList plugins{ "Fallout4.esm", "dlccoast.esm", "dlcnukaworld.esm", "other.esp" };
		CHECK(manifest.requiredPlugins == plugins);
		WriteFile(a_directory / "Pack.toml", cs::WritePreset("Pack", manifest, toml::table{ { "features", features } }));
		const auto pack = cs::ReadPreset(a_directory / "Pack.toml", false);
		CHECK(pack.warnings.empty() && *pack.layer["features"].as_table() == features);
	}

	// Commits go through the binding onto a real store file.
	void TestSettingsTransactions(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		namespace llf = cs::features::light_limit_fix;
		using Binding = LiveSettings<llf::kSchema>;
		const auto open = [&](Binding& a_binding, std::string_view a_file) {
			WriteFile(a_path, a_file);
			CHECK(InitializeAt(a_path, a_registry).error.empty());
			a_binding.section = { "features", "LightLimitFix", "settings" };
			std::string error;
			CHECK(a_binding.Configure(GetRoot()["features"]["LightLimitFix"].ref<toml::table>(), error));
		};
		const auto commit = [](Binding& a_binding, std::string_view a_values, Scope a_scope, Persist a_persist) {
			std::string error;
			auto prepared = a_binding.Prepare(toml::parse(a_values), a_scope, a_persist, error);
			CHECK(prepared.has_value());
			std::array transaction{ std::move(*prepared) };
			return ApplyPreparedLiveSettings(transaction);
		};

		{
			Binding binding;
			open(binding, "");
			// Another section and an unrelated key edited by hand since the load.
			WriteFile(a_path, "[features.LightLimitFix.settings]\nlocal_shadow_slots = 32\n[features.Upscaling.settings]\nquality_mode = 3\n");
			CHECK(commit(binding, "enable_local_shadows = true\nlocal_shadow_filter_scale = 1.5\n", Scope::kImmediate, Persist::kNow));
			CHECK(binding.Get().enableLocalShadows && binding.Get().localShadowFilterScale == 1.5f);
			const auto table = LoadFile(a_path).table;
			const auto stored = table["features"];
			CHECK(stored["LightLimitFix"]["settings"]["enable_local_shadows"].value<bool>() == true);
			CHECK(stored["LightLimitFix"]["settings"]["local_shadow_filter_scale"].value<double>() == 1.5);
			CHECK(stored["LightLimitFix"]["settings"]["local_shadow_slots"].value<std::int64_t>() == 32);
			CHECK(stored["Upscaling"]["settings"]["quality_mode"].value<std::int64_t>() == 3);
		}
		{
			Binding binding;
			open(binding, "");
			CHECK(commit(binding, "derive_unauthored_lights = true\n", Scope::kAll, Persist::kNow));
			CHECK(!binding.Get().deriveUnauthoredLights);
			CHECK(binding.RestartPending().size() == 1);
			CHECK(LoadFile(a_path).table["features"]["LightLimitFix"]["settings"]["derive_unauthored_lights"].value<bool>() == true);
		}
		{
			Binding binding;
			open(binding, "");
			WriteFile(a_path, "[features.LightLimitFix.settings]\nderive_unauthored_lights = true\n");
			const auto before = ReadFile(a_path);
			const auto stored = toml::parse(before);
			binding.ReloadNext(stored["features"]["LightLimitFix"].as_table());
			CHECK(ReadFile(a_path) == before);
			CHECK(binding.RestartPending().size() == 1);
		}
		{
			Binding binding({ .finalize = [](const llf::Settings& a_previous) {
				if (!a_previous.enableLocalShadows)
					throw std::runtime_error("Effect finalization failed");
			} });
			open(binding, "");
			const auto before = ReadFile(a_path);
			try {
				(void)commit(binding, "enable_local_shadows = true\nderive_unauthored_lights = true\n", Scope::kAll, Persist::kNow);
				CHECK(false);
			} catch (const std::runtime_error&) {
				CHECK(!binding.Get().enableLocalShadows);
				CHECK(binding.RestartPending().empty());
				CHECK(ReadFile(a_path) == before);
			}
		}
	}

	void TestLightAuthoring(const std::filesystem::path& a_directory)
	{
		using namespace cs::features::light_limit_fix;
		std::vector<LightDefinition> definitions;
		std::string error;
		CHECK(ParseLightDefinitions(toml::parse(R"(
[[lights]]
plugin = "Test.esm"
form_id = 0x800
inverse_square = true
linear = true
cutoff = 0.1
size = 2.0
[[references]]
plugin = "Test.esm"
form_id = 0x801
inverse_square = false
color = "#FF8000"
fade = 1.5
radius = 300
offset = [0, 0.1, -12]
flags = ["negative", "pulse_slow"]
)"),
			definitions, error));
		CHECK(definitions.size() == 2);
		if (definitions.size() != 2)
			return;

		for (const char* invalid : {
				 R"([[lights]]
plugin = "Test.esm"
form_id = 0x1000800
)",
				 R"([[lights]]
plugin = "Test.esm"
form_id = 0x800
inverse_square = "true"
)",
				 R"([[lights]]
plugin = "Test.esm"
form_id = 0x800
size = nan
)",
				 R"([[lights]]
plugin = "Test.esm"
form_id = 0x800
offset = [0, 0, 1]
)",
				 R"([[lights]]
plugin = "Test.esm"
form_id = 0x800
color = "orange"
)",
				 R"([[lights]]
plugin = "Test.esm"
form_id = 0x800
flags = ["blink"]
)" }) {
			CHECK(!ParseLightDefinitions(toml::parse(invalid), definitions, error));
			CHECK(definitions.size() == 2);
		}

		// A bad document is rejected alone; the rest still load.
		std::filesystem::create_directories(a_directory);
		WriteFile(a_directory / "a.toml", "[[lights]]\nplugin = \"Test.esm\"\nform_id = 0x800\n");
		WriteFile(a_directory / "b.toml", "[[lights]]\nplugin = \"Test.esm\"\nform_id = 0x801\nbrightness = 300\n");
		WriteFile(a_directory / "c.toml", "[[lights]\n");
		WriteFile(a_directory / "d.toml", "[[references]]\nplugin = \"Test.esm\"\nform_id = 0x802\n");
		LightDocuments documents;
		CHECK(LoadLightDefinitions(a_directory, documents, error));
		CHECK(documents.definitions.size() == 2);
		CHECK(documents.rejected.size() == 2);

		// The editor's file round-trips and leaves the author files alone.
		const auto author = LoadFile(a_directory / "a.toml").table;
		CHECK(SaveEditorLights(a_directory, definitions, error));
		CHECK(LoadLightDefinitions(a_directory, documents, error));
		CHECK(documents.editor == definitions);
		CHECK(documents.definitions.size() == 2 && documents.editorError.empty());
		CHECK(LoadFile(a_directory / "a.toml").table == author);

		// A broken editor file is reported, so nothing overwrites it.
		WriteFile(a_directory / "CSEditor.toml", "[[lights]\n");
		CHECK(LoadLightDefinitions(a_directory, documents, error));
		CHECK(documents.editor.empty() && !documents.editorError.empty());
	}
}

int main()
{
	const auto directory = std::filesystem::temp_directory_path() / "fo4cs-feature-config-tests";
	std::filesystem::remove_all(directory);
	std::filesystem::create_directories(directory);
	try {
		const auto registry = BuildFullRegistry();
		TestRegistry(registry);
		TestDocument(registry, directory / "settings.toml");
		TestInvalidDocument(registry, directory / "invalid.toml");
		TestExternalEdits(registry, directory / "external.toml");
		TestFeatureSwitch();
		TestEffectPasses();
		TestNativeAO();
		TestSettingsTransactions(registry, directory / "transactions.toml");
		TestSceneOverrides(registry, directory / "weather.toml");
		TestPresetStack(registry, directory / "Presets");
		TestPresetPictures(directory / "Pictures");
		TestMergedRows(registry, directory / "Presets");
		TestLightAuthoring(directory / "Lights");
		RunTruePbrTests(std::filesystem::path(FO4CS_TRUEPBR_TEST_DATA));
		RunSkinMaterialTests();
	} catch (const std::exception& error) {
		std::cerr << "Unexpected exception: " << error.what() << '\n';
		++cs::tests::failures;
	}
	std::error_code ignored;
	std::filesystem::remove_all(directory, ignored);
	if (cs::tests::failures) {
		std::cerr << cs::tests::failures << " check(s) failed\n";
		return 1;
	}
	std::cout << "FeatureConfig tests passed\n";
	return 0;
}
