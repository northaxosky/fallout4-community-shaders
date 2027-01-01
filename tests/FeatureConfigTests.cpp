#include "Authoring/LightAuthoring.h"
#include "CSEditorSettings.h"
#include "CloudShadowsSettings.h"
#include "DynamicCubemapsSettings.h"
#include "ExtendedMaterialsSettings.h"
#include "FrameGenerationSettings.h"
#include "GradingData.h"
#include "GrassLightingSettings.h"
#include "GrassOptimizationsSettings.h"
#include "HDRDisplaySettings.h"
#include "HairSpecularSettings.h"
#include "ImageBasedLightingSettings.h"
#include "LODBlendingSettings.h"
#include "LightLimitFixSettings.h"
#include "PathTracingSettings.h"
#include "PerformanceOverlaySettings.h"
#include "PostProcessingSettings.h"
#include "RealRainSettings.h"
#include "Render/TemporalRenderSettings.h"
#include "RenderDocSettings.h"
#include "SceneEdits.h"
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
#include <limits>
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
			std::pair{ "PerformanceOverlay", MakeSchemaView(performance_overlay::kSchema) },
			std::pair{ "PostProcessing", MakeSchemaView(post_processing::kSchema) },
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

	void TestFieldList()
	{
		constexpr auto packed = std::apply([](const auto&... fields) { return Schema{ FieldList{ fields... } }; }, core::kLogging.fields);
		static_assert(packed.Find(&core::Logging::dumpHotkey).key == "dump_hotkey");
		const auto expected = MakeSchemaView(core::kLogging);
		const auto actual = MakeSchemaView(packed);
		CHECK(std::ranges::equal(expected, actual, {}, &FieldView::key, &FieldView::key));

		core::Logging value;
		std::string error;
		CHECK(ParseTable(packed, toml::parse("level = 'trace'\ntelemetry = true\ndump_hotkey = 'F9'"), value, error));
		CHECK(value.level == "trace" && value.telemetry && value.dumpHotkey == "F9");
		CHECK(SerializeFull(packed, value) == SerializeFull(core::kLogging, value));
		CHECK(SerializeDelta(packed, value, {}) == SerializeDelta(core::kLogging, value, {}));
		CHECK(!ParseTable(packed, toml::parse("level = 'info'\ntelemetry = []"), value, error));
		CHECK(value.level == "trace" && value.telemetry);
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
	void TestSceneFiles(const Registry& registry, const std::filesystem::path& root)
	{
		using namespace cs::features::post_processing;
		const auto folder = root / "Scenes";
		std::filesystem::create_directories(folder);
		CHECK(SceneLayers::Load(root)->Empty());
		WriteFile(folder / "10.toml", R"(
[weather."0x1~A.esm"]
exposure_ev = -1.0
saturation = 0.5
[weather."0x1~A.esm".Day]
contrast = 0.8
[cell."0x4~A.esm"]
saturation = 0.75
entryTransitions = { saturation = 2.0 }
)");
		WriteFile(folder / "20.toml", R"(
[weather."0x1~a.esm"]
saturation = 1.5
bloom_scale = 1.5
)");
		WriteFile(root / "Scenes.toml", R"(
[weather."0x1~a.esm"]
exposure_ev = 1.0
)");
		auto layers = SceneLayers::Load(root);
		CHECK(layers->HasRules("cell/") && !layers->HasRules("image/"));
		const Settings base;
		SceneContext c;
		c.place = { 1, 3 };
		c.weather = "0x1~a.esm";
		const auto fromFiles = layers->Resolve(base, c, 0);
		CHECK(fromFiles.exposure_ev == 1 && fromFiles.saturation == .5f);
		CHECK(fromFiles.bloom_scale == 1.5f && fromFiles.contrast == .8f);
		const auto config = root / "settings.toml";
		WriteFile(config, "[features.PostProcessing.settings]\nexposure_ev = 0.75\n");
		CHECK(InitializeAt(config, registry).error.empty());
		cs::scene::Overrides weather;
		const auto fields = MakeSchemaView(kSchema);
		for (const auto& field : fields) {
			if (std::holds_alternative<cs::settings::Float3>(field.defaultValue))
				CHECK(field.numericVector == (field.key != "Tint" && field.key != "BorderColor"));
		}
		weather.Bind("PostProcessing", fields);
		constexpr auto layer = cs::scene::Layer::kWeather;
		const auto profile = toml::parse(R"(
__enabled = true
exposure_ev = 2.0
saturation = 1.0
slope = [1.5, 1.0, 0.9]
cdlOffset = [-0.25, 0.0, 0.25]
exposureTemperatureTint = [1.0, 65.0, -0.1]
ChromaticAberration = [-1.75, -0.8, 0.0]
BorderColor = [0.25, 0.5, 0.75]
)");
		std::string error;
		CHECK(weather.Set(layer, "0x1~A.esm", &profile, error));
		const auto changed = weather.Revision();
		const auto bad = toml::parse("physical_lens = true\n");
		CHECK(!weather.Set(layer, "0x1~A.esm", &bad, error) && weather.Revision() == changed);
		CHECK(weather.Save(layer));
		const auto stored = LoadFile(config);
		const auto section = stored.table["features"]["PostProcessing"];
		CHECK(section["settings"]["exposure_ev"].value<double>() == .75);
		cs::scene::Overrides restart;
		restart.Bind("PostProcessing", MakeSchemaView(kSchema));
		std::vector<std::string> warnings;
		for (auto* entry : restart.Sections())
			entry->Configure(section.ref<toml::table>(), warnings);
		CHECK(warnings.empty());
		CHECK(restart.Get(layer, "0x1~a.esm") == weather.Get(layer, "0x1~a.esm"));
		layers->SetWeather(restart);
		const auto resolved = layers->Resolve(base, c, 0);
		CHECK(resolved.exposure_ev == 2);
		CHECK(resolved.slope[0] == 1.5f && resolved.cdlOffset[0] == -.25f);
		CHECK(resolved.exposureTemperatureTint[1] == 65.f && resolved.exposureTemperatureTint[2] == -.1f);
		CHECK(resolved.ChromaticAberration[0] == -1.75f && resolved.BorderColor[2] == .75f);
		c.place.cell = 4;
		c.locations = { "cell/0x4~a.esm" };
		CHECK(layers->Resolve(base, c, 1).saturation == .875f);
		c.place.cell = 3;
		c.locations.clear();
		c.weather = "0x2~a.esm";
		c.previous = "0x1~a.esm";
		c.weight = .25f;
		CHECK(layers->Resolve(base, c, 1).exposure_ev == 1.5f);
		c.previous.clear();
		c.weight = .75f;
		CHECK(layers->Resolve(base, c, 1).exposure_ev == .5f);
		layers->Reset();
		CHECK(layers->Resolve(base, c, 1).exposure_ev == base.exposure_ev);
		c.weather = "0x1~a.esm";
		c.weight = 1;
		CHECK(restart.Set(layer, c.weather, nullptr, error));
		layers->SetWeather(restart);
		CHECK(layers->Resolve(base, c, 0).exposure_ev == 1);
		const auto previousFile = ReadFile(root / "Scenes.toml");
		const SceneEdits::Address cell{ "cell", "0x4~a.esm" };
		const cs::settings::Value strength{ 1.75f };
		const auto blank = SceneEdits::Read(root);
		SceneEdits::Save(root, blank, cell, "saturation", &strength, 4.f);
		auto saved = SceneEdits::Read(root);
		CHECK(SceneEdits::Find(saved, cell) != nullptr);
		auto edited = SceneLayers::Load(root);
		edited->Resolve(base, c, 0);
		c.place.cell = 4;
		c.locations = { "cell/0x4~a.esm" };
		CHECK(edited->Resolve(base, c, 2).saturation == 1.125f);
		CHECK(edited->Resolve(base, c, 2).saturation == 1.75f);
		const auto refused = [&](const toml::table& source, const SceneEdits::Address& where, const cs::settings::Value& v) {
			try {
				SceneEdits::Save(root, source, where, "saturation", &v, {});
				return false;
			} catch (const std::exception&) {
				return SceneEdits::Read(root) == saved;
			}
		};
		CHECK(refused(blank, cell, .4f));
		CHECK(refused(saved, cell, 5.f));
		CHECK(refused(saved, { "time", "Day" }, false));
		const cs::settings::Value contrast{ 1.3f };
		SceneEdits::Save(root, saved, { "time", "Day" }, "contrast", &contrast, {});
		SceneEdits::Save(root, SceneEdits::Read(root), cell, "saturation", nullptr, {});
		saved = SceneEdits::Read(root);
		CHECK(SceneEdits::Find(saved, cell) == nullptr);
		CHECK(saved["time"]["Day"]["contrast"].value<float>() == 1.3f);
		CHECK(SceneLayers::Load(root)->Resolve(base, c, 0).saturation == .75f);
		CHECK(ReadFile(root / "Scenes.toml") == previousFile);
		const SceneEdits::Address day{ "weather", "0x1~a.esm", "Day" };
		SceneEdits::Save(root, saved, day, "saturation", &strength, {});
		saved = SceneEdits::Read(root);
		CHECK(SceneEdits::Find(saved, day) != nullptr);
		SceneContext noon;
		noon.weather = "0x1~a.esm";
		noon.hour = 12;
		noon.weight = 1;
		CHECK(SceneLayers::Load(root)->Resolve(base, noon, 0).saturation == 1.75f);
		CHECK(refused(saved, { "weather", "0x1~a.esm" }, false));
		SceneEdits::Save(root, saved, day, "saturation", nullptr, {});
		CHECK(SceneEdits::Find(SceneEdits::Read(root), day) == nullptr);
		SceneEdits::Pause(root, SceneEdits::Read(root), cell, "saturation", true);
		CHECK(SceneLayers::Load(root)->Resolve(base, c, 0).saturation == fromFiles.saturation);
		SceneEdits::Pause(root, SceneEdits::Read(root), cell, "saturation", false);
		CHECK(SceneLayers::Load(root)->Resolve(base, c, 0).saturation == .75f);
		SceneEdits::Save(root, SceneEdits::Read(root), cell, "saturation", &strength, 4.f);
		const cs::settings::Value active{ true };
		SceneEdits::Save(root, SceneEdits::Read(root), cell, "lens_flare", &active, {});
		saved = SceneEdits::Read(root);
		const auto preview = SceneEdits::Transfer(saved, cell, day, false);
		CHECK(preview.copied == 1 && preview.incompatible == 1);
		CHECK(SceneEdits::Transfer(saved, cell, cell, true).copied == 0);
		SceneEdits::CopyBatch(root, saved, cell, { day }, false);
		saved = SceneEdits::Read(root);
		CHECK(SceneLayers::Load(root)->Resolve(base, noon, 0).saturation == 1.75f);
		CHECK(!SceneEdits::Find(saved, day)->contains("entryTransitions"));
		CHECK(SceneEdits::Transfer(saved, cell, day, false).conflicts == 1);
		CHECK(SceneEdits::Transfer(saved, cell, day, false).copied == 0);
		SceneEdits::Pause(root, saved, cell, "saturation", true);
		saved = SceneEdits::Read(root);
		CHECK(SceneEdits::Find(saved, cell)->contains("saturation"));
		SceneEdits::CopyBatch(root, saved, cell, { day }, true);
		saved = SceneEdits::Read(root);
		CHECK(SceneEdits::Paused(SceneEdits::Find(saved, day), "saturation"));
		CHECK(SceneLayers::Load(root)->Resolve(base, noon, 0).saturation == fromFiles.saturation);
		const SceneEdits::Address other{ "location", "0x10~a.esm" };
		SceneEdits::CopyBatch(root, saved, cell, { other }, false);
		saved = SceneEdits::Read(root);
		CHECK((*SceneEdits::Find(saved, other))["entryTransitions"]["saturation"].value<float>() == 4.f);
		const SceneEdits::Address night{ "weather", "0x1~a.esm", "Night" };
		const SceneEdits::Address street{ "cell", "0x11~a.esm" };
		SceneEdits::Pause(root, saved, cell, "saturation", false);
		saved = SceneEdits::Read(root);
		SceneEdits::Targets selected{ cell, other, street, night, night };
		SceneEdits::AddPeriods(selected, day, cell);
		CHECK(selected.size() == 9);
		const auto plan = SceneEdits::Preview(saved, cell, selected, false);
		CHECK(plan.copied == 7 && plan.conflicts == 3 && plan.incompatible == 6);
		SceneEdits::CopyBatch(root, saved, cell, selected, false);
		auto batch = SceneEdits::Read(root);
		CHECK(SceneEdits::Paused(SceneEdits::Find(batch, day), "saturation"));
		CHECK((*SceneEdits::Find(batch, street))["entryTransitions"]["saturation"].value<float>() == 4.f);
		CHECK((*SceneEdits::Find(batch, street))["lens_flare"].value_or(false));
		CHECK(SceneEdits::Find(batch, night)->size() == 1);
		CHECK(SceneEdits::Preview(batch, cell, selected, false).copied == 0);
		CHECK(SceneEdits::Preview(batch, cell, selected, true).copied == 10);
		bool stale = false;
		try {
			SceneEdits::CopyBatch(root, saved, cell, selected, true);
		} catch (const std::exception&) {
			stale = true;
		}
		CHECK(stale && SceneEdits::Read(root) == batch);
		SceneEdits::CopyBatch(root, batch, cell, selected, true);
		batch = SceneEdits::Read(root);
		CHECK(!SceneEdits::Paused(SceneEdits::Find(batch, day), "saturation"));
		CHECK(SceneLayers::Load(root)->Resolve(base, noon, 0).saturation == 1.75f);
		SceneEdits::Targets periods;
		SceneEdits::AddPeriods(periods, { "time" }, { "time", "Day" });
		CHECK(periods.size() == 5 && periods.contains(SceneEdits::Address{ "time", "Night" }));
		SceneEdits::AddPeriods(periods, { "interior" }, cell);
		CHECK(periods.size() == 5);
		CHECK(ReadFile(root / "Scenes.toml") == previousFile);
		c.locations.clear();
		WriteFile(folder / "20.toml", "[interior]\nbogus = true\n");
		bool rejected = false;
		try {
			layers = SceneLayers::Load(root);
		} catch (const std::exception&) {
			rejected = true;
		}
		CHECK(rejected && layers->Resolve(base, c, 0).saturation == .5f);
	}

	void TestSceneGrades()
	{
		using namespace cs::features::post_processing;
		Settings base;
		base.displayLutPath0 = "night.dds";
		base.displayLutPath1 = "dawn.dds";
		base.displayLutPath2 = "day.dds";
		base.displayLutPath3 = "storm.dds";
		base.displayLutLog1 = 3;
		base.finishingLutPath0 = "film.dds";
		base.finishingLutPath1 = "warm.dds";
		base.finishingLutStrength = { 1, .25f, 1, 1 };
		SceneLayers layers(toml::parse(R"(
periodTransitionHours = 1.0
[time.Night]
displayLutWeights = [1.0, 0.0, 0.0, 0.0]
finishingLutWeights = [1.0, 0.0, 0.0, 0.0]
[time.Dawn]
displayLutWeights = [0.0, 1.0, 0.0, 0.0]
finishingLutWeights = [0.0, 1.0, 0.0, 0.0]
[time.Day]
displayLutWeights = [0.0, 0.0, 1.0, 0.0]
[weather."0x2~A.esm".Day]
displayLutWeights = [0.0, 0.0, 0.0, 1.0]
[interior]
finishingLutWeights = [0.5, 0.0, 0.0, 0.0]
)"));
		SceneContext scene;
		scene.hour = 23.75f;
		CHECK(layers.Resolve(base, scene, 0).displayLutWeights[0] == 1);
		scene.hour = 0;
		CHECK(layers.Resolve(base, scene, 0).displayLutWeights[0] == 1);
		scene.hour = 5.5f;
		const auto dawn = layers.Resolve(base, scene, 0);
		CHECK(dawn.displayLutPath1 == base.displayLutPath1 && dawn.displayLutWeights[0] == .5f && dawn.displayLutWeights[1] == .5f);
		LutDimensions sizes;
		sizes.fill({ 16, 16, 16 });
		auto data = MakeGrade(dawn);
		ResolveGradeLuts(data, dawn, sizes);
		CHECK(data.displayLutCount == 2 && data.builtinGradingWeight == 0 && data.finishingLutCount == 2);
		CHECK(data.finishingLuts[0][3] == .5f && data.finishingLuts[1][3] == .125f && data.finishingIdentityWeight == .375f);
		sizes[0] = sizes[4] = {};
		data = MakeGrade(dawn);
		const auto slots = ResolveGradeLuts(data, dawn, sizes);
		CHECK(slots[0] == 1 && slots[4] == 5 && data.displayLuts[0].logMode == 3);
		CHECK(data.displayLutCount == 1 && data.builtinGradingWeight == .5f && data.finishingIdentityWeight == .875f);

		scene.hour = 12;
		scene.previous = "0x1~a.esm";
		scene.weather = "0x2~a.esm";
		scene.weight = .25f;
		const auto weather = layers.Resolve(base, scene, 0);
		CHECK(weather.displayLutWeights[2] == .75f && weather.displayLutWeights[3] == .25f);
		scene.previous.clear();
		scene.weight = .75f;
		const auto later = layers.Resolve(base, scene, 0);
		CHECK(later.displayLutWeights[2] == .25f && later.displayLutWeights[3] == .75f);
		scene.interior = true;
		const auto inside = layers.Resolve(base, scene, 0);
		CHECK(inside.displayLutWeights == base.displayLutWeights && inside.finishingLutWeights[0] == .5f);

		// Default imported climate. Skyrim centres the six transitions on shifted boundaries.
		SceneContext climate;
		SceneLayers empty(toml::table{});
		CHECK(!base.skyrim_scenes && !base.ease_weather && empty.Resolve(base, climate, 0).AdaptationRange == base.AdaptationRange);
		base.skyrim_scenes = true;
		base.ease_weather = true;
		constexpr std::array hours{ 6.25f, 8.5f, 12.f, 17.25f, 19.5f, 0.f };
		for (std::size_t i = 0; i < hours.size(); ++i) {
			climate.hour = hours[i];
			CHECK(empty.Resolve(base, climate, 0).AdaptationRange == base.*kPeriodRanges[i]);
		}
		climate.hour = 5.25f;
		const auto early = empty.Resolve(base, climate, 0).AdaptationRange;
		CHECK(early[0] == -1.3447265625f && early[1] == .5517578125f);
		climate.interior = true;
		const auto indoors = empty.Resolve(base, climate, 0);
		CHECK(indoors.Threshold == 2 && indoors.ThresholdEV == 7 && indoors.MeterRange(true) == base.InteriorAdaptationRange);
		CHECK(&empty.Resolve(base, climate, 0, true) == &base);

		SceneLayers authored(toml::parse(R"(
[time.Dawn]
AdaptationRange = [-2.0, 1.0]
[weather."0x2~A.esm".Dawn]
AdaptationRange = [-4.0, 1.0]
[interior]
Threshold = 4.0
)"));
		CHECK(authored.Resolve(base, climate, 0).Threshold == 4);
		climate.interior = false;
		climate.hour = 5.5f;
		climate.previous = "0x1~a.esm";
		climate.weather = "0x2~a.esm";
		climate.weight = .25f;
		const auto eased = authored.Resolve(base, climate, 0).AdaptationRange;
		CHECK(eased[0] == -1.853515625f && eased[1] == .75f);
		base.ease_weather = false;
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange[0] == -2.f);
		climate.previous.clear();
		climate.weight = 1;
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange[0] == -2.75f);
		authored.Reset();
		base.ease_weather = true;
		climate.weight = .25f;
		// Missing previous weather after a load blends from the time layer.
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange == eased);
		climate.previous = climate.weather;
		climate.weather.clear();
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange[0] == -1.75f);
		// Lose the previous weather pointer mid-transition and retain the same endpoint.
		climate.weather = "0x1~a.esm";
		climate.previous.clear();
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange[0] == -2.646484375f);
		climate.weight = 1;
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange[0] == -1.75f);
		climate.weather = "0x2~a.esm";
		climate.weight = .25f;
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange == eased);
		authored.Reset();
		base.skyrim_scenes = false;
		base.ease_weather = false;
		CHECK(authored.Resolve(base, climate, 0).AdaptationRange[0] == -3.5f);

		try {
			(void)SceneLayers(toml::parse("[time.Day]\ndisplayLutPath0 = 'day.dds'"));
			FAIL("Continuous scenes must reject LUT path switches");
		} catch (const std::runtime_error&) {
		}
	}

	void TestPostProcessing(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		using Binding = LiveSettings<cs::features::post_processing::kSchema>;
		WriteFile(a_path, "[features.PostProcessing]\nload = true\n[features.PostProcessing.settings]\npivot = 0.0\nAnamorphism = 0.0\nAdaptationRange = [22.0, -11.0]\nAdaptArea = [1.5, -0.5]\n");
		CHECK(InitializeAt(a_path, a_registry).error.empty());
		Binding grade({ .normalize = cs::features::post_processing::Normalize });
		const auto defaults = grade.DefaultSettings();

		CHECK(!defaults.camera && !defaults.lens_flare && !defaults.border && defaults.PurkinjeStrength == 0.0f);
		using namespace cs::features::post_processing;
		const auto original = MakeGrade(defaults);
		auto direct = defaults;
		direct.skipLUT = true;
		CHECK(!original.skipLUT && MakeGrade(direct).skipLUT == 1);
		CHECK(original.cinematic[0] == 1.f && original.cinematic[3] == 10.f && original.enableTonemap);
		CHECK(original.curve[0] == 1.f && original.logType == 9u);
		auto testGrade = defaults;
		testGrade.gameFadeBlend = 0;
		testGrade.LutPath = "test.png";
		CHECK(defaults.lut_strength == 1.f);
		testGrade.lut_strength = .5f;
		CHECK(MakeGrade(testGrade) == original);
		testGrade.oklchColorMixer3[1] = 0.5f;
		CHECK(MakeGrade(testGrade) != original && MakeGrade(testGrade).cinematic[0] == 0);
		for (std::size_t i = 0; i < kCurves.size(); ++i) {
			testGrade.currentTonemapper = kCurves[i].value;
			auto data = MakeGrade(testGrade);
			CHECK(data.cinematic[3] == static_cast<float>(i));
			CHECK(data.curve == kCurveParams[i].defaults);
		}
		testGrade.currentTonemapper = CurveId::kOpenDRT;
		auto drt = MakeGrade(testGrade);
		CHECK(drt.openDrt[2] == 1u && std::bit_cast<float>(drt.openDrt[4]) == 100.f);
		CHECK(drt.workingToTonemap == drt.workingToXYZ);
		for (unsigned ws = 0; ws < kSpaces.size(); ++ws) {
			const auto to = Convert(0, ws), from = Convert(ws, 0);
			for (unsigned r = 0; r < 3; ++r)
				for (unsigned c = 0; c < 3; ++c) {
					float value = 0;
					for (unsigned k = 0; k < 3; ++k) value += from[r][k] * to[k][c];
					CHECK(std::abs(value - (r == c ? 1.f : 0.f)) < 0.0001f);
				}
		}
		CHECK(!defaults.physical_glare && defaults.GlareThresholdEV == 8 && defaults.FFTResolution == 1024);
		auto glare = defaults;
		glare.FFTResolution = 257;
		glare.FlareResolution = 129;
		glare.ghost_kernels[6] = 8;
		glare.GhostColor3[3] = -1;
		Normalize(glare);
		CHECK(glare.FFTResolution == 512);
		CHECK(glare.FlareResolution == 256 && glare.ghost_kernels[6] == 4 && glare.GhostColor3[3] == 0);
		CHECK(!defaults.motion_blur && defaults.SampleCount == 8 && defaults.MotionScale() == 500.f);
		auto motion = defaults;
		for (unsigned i = 0; i < 5; ++i) {
			motion.ScalePreset = i;
			CHECK(motion.MotionScale() == static_cast<float>(i + 1) * 100.f);
		}
		motion.cinematic_camera = true;
		CHECK(motion.MotionScale() == 300.f);
		motion.ShutterAngleDeg = 1;
		CHECK(motion.MotionScale() == 10.f);
		motion.ShutterAngleDeg = 360;
		CHECK(motion.MotionScale() == 600.f);
		auto camera = defaults;
		CHECK(!camera.FollowGameCamera);
		CHECK(camera.RequestedFov(2.f) == 0);
		auto film = camera;
		film.FollowGameCamera = film.DriveWorldFOV = true;
		film.FilmbackPreset = 1;
		CHECK(film.GateWidth(2) == 24.89f);
		film.GateFit = 1;
		CHECK(film.GateWidth(2) == 37.32f);
		film.FilmbackPreset = 0;
		film.focus_length_mm = 24;
		const auto rendered = [&](float aspect) {
			const float radians = std::numbers::pi_v<float> / 360.f;
			return std::atan(std::tan(film.RequestedFov(aspect) * radians) * aspect / (16.f / 9.f)) / radians;
		};
		CHECK(std::abs(rendered(2) - 90.f) < .001f);
		CHECK(std::abs(film.RequestedFov(2) - film.RequestedFov(2.5f)) < .001f);
		film.GateFit = 0;
		film.focus_length_mm = 50;
		CHECK(std::abs(rendered(1920.f / 810.f) - 39.59775f) < .001f);
		film.GateFit = 1;
		CHECK(film.ResolveOptics(1, 2).focalLengthMM == 24);
		CHECK(film.ResolveOptics(1, 2.5f).sensorWidthMM == 60);
		WorldFov controller;
		float world = 80;
		const auto status = [&](float requested) -> std::string_view { return WorldFov::Status(requested, controller.applied, world); };
		CHECK(status(0) == "Inactive" && status(90) == "Pending");
		CHECK(std::string_view(WorldFov::Status(90, 90, 0)) == "Unavailable");
		controller.Set(world, 90);
		CHECK(world == 90 && status(90) == "Applied");
		world = 55;
		CHECK(status(90) == "Overridden");
		controller.Set(world, 90);
		CHECK(world == 55);
		controller.Set(world, 0);
		CHECK(world == 55 && status(0) == "Inactive");
		controller.Set(world, 70);
		controller.Set(world, 100);
		controller.Set(world, 0);
		CHECK(world == 55);
		CHECK(camera.ResolveOptics(2).focalLengthMM == camera.focus_length_mm);
		CHECK(camera.FocusLength(37, false) == 37 && camera.FocusLength(37, true) == 18);
		camera.targetFocus = true;
		camera.targetFocusFocalLength = 72;
		CHECK(camera.FocusLength(37, false) == 72 && camera.FocusLength(37, true) == 18);
		camera.targetFocus = false;
		camera.FollowGameCamera = true;
		camera.SensorWidthMM = 36;
		camera.HighlightShapeRotationAngle = 0.75f;
		camera.BokehBladeCount = 14;
		camera.FNumber = 1.4f;
		CHECK(camera.FocusLength(37, true) == 37);
		const auto wide = camera.ResolveOptics(1);
		CHECK(wide.focalLengthMM == 18 && std::abs(wide.horizontalFov - 90) < 0.001f && wide.vignetteRatio == 0.5f);
		CHECK(wide.rotationDegrees == -90 && wide.blades == 14 && wide.fNumber == 1.4f);
		CHECK(camera.ResolveOptics(2).focalLengthMM == 36);
		CHECK(camera.ResolveOptics(0).horizontalFov == camera.LensFOV);
		CHECK(camera.ResolveOptics(-1).vignetteRatio == camera.FocalLength);
		CHECK(camera.ResolveOptics(std::numeric_limits<float>::quiet_NaN()).focalLengthMM == camera.focus_length_mm);
		camera.physical_lens = camera.physical_glare = true;
		CHECK(camera.ResolveOptics(2).fNumber == 1.4f);
		struct Cell
		{
			std::vector<const int*>* regions{};
			unsigned reads{};
			auto* GetRegionList(bool create)
			{
				CHECK(!create);
				++reads;
				return regions;
			}
		};
		Cell cell;
		const int a = 1, b = 2;
		CHECK(SceneContext::SelectRegion(&b, cell) == &b && !cell.reads);
		CHECK(!SceneContext::SelectRegion<int>(nullptr, cell));
		std::vector<const int*> regions{ nullptr };
		cell.regions = &regions;
		CHECK(!SceneContext::SelectRegion<int>(nullptr, cell));
		regions.insert(regions.end(), { &a, &b });
		CHECK(SceneContext::SelectRegion<int>(nullptr, cell) == &a);
		CHECK(SceneContext::SelectRegion(&b, cell) == &b && cell.reads == 3);

		SceneLayers scenes(toml::parse(R"(
locationTransitionSeconds = 2.0
[time.Day]
exposure_ev = 1.0
[time.Sunset]
exposure_ev = 3.0
[weather."0x1~A.esm".Day]
lut_strength = 0.0
exposure_ev = -1.0
[interior]
camera = true
exposure_ev = -2.0
[cell."0x2~a.esm"]
exposure_ev = 2.0
)"));
		SceneContext scene;
		scene.weather = "0x1~a.esm";
		scene.previous = "0x3~a.esm";
		scene.weight = .25f;
		CHECK(scenes.Resolve(defaults, scene, 0).exposure_ev == .5f);
		CHECK(scenes.Resolve(defaults, scene, 0).lut_strength == .75f);
		scene.weight = 1;
		scene.hour = 16.5f;
		CHECK(scenes.Resolve(defaults, scene, 0).exposure_ev == 1.f);
		scene.interior = true;
		CHECK(scenes.Resolve(defaults, scene, 0).exposure_ev == -2.f);
		scene.locations = { "cell/0x2~a.esm" };
		CHECK(scenes.Resolve(defaults, scene, 0).exposure_ev == 2.f);
		CHECK(scenes.Resolve(defaults, scene, 1).exposure_ev == 2.f);
		scene.locations.clear();
		scenes.Reset();
		CHECK(scenes.Resolve(defaults, scene, 0).camera && !defaults.camera);
		scene.interior = false;
		scene.weather.clear();
		scene.hour = 0;
		auto imported = defaults;
		imported.exposure_ev = .75f;
		CHECK(scenes.Resolve(imported, scene, 0).exposure_ev == .75f);
		SceneLayers places(toml::parse(R"(
[type."0x4~A.esm"]
exposure_ev = -1.0
saturation = 0.8
[region."0x5~a.esm"]
exposure_ev = 1.5
[location."0x6~a.esm"]
exposure_ev = 2.0
)"));
		scene.locations = { "type/0x4~a.esm", "region/0x5~a.esm" };
		CHECK(places.Resolve(imported, scene, 0).exposure_ev == 1.5f);
		CHECK(places.Resolve(imported, scene, 0).saturation == .8f);
		CHECK(&places.Resolve(imported, scene, 0, true) == &imported);
		scene.locations.push_back("location/0x6~a.esm");
		CHECK(places.Resolve(imported, scene, 0).exposure_ev == 2.f);
		CHECK(imported.exposure_ev == .75f && imported.saturation == defaults.saturation);
		scene.locations.clear();
		SceneLayers durations(toml::parse(R"(
locationTransitionSeconds = 2.0
[cell."0x2~a.esm"]
exposure_ev = 2.0
saturation = 0.5
entryTransitions = { exposure_ev = 4.0 }
)"));
		scene.place = { 1, 1 };
		durations.Resolve(defaults, scene, 0);
		scene.place.cell = 2;
		scene.locations = { "cell/0x2~a.esm" };
		for (float delta : { -1.f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() }) {
			const auto& frozen = durations.Resolve(defaults, scene, delta);
			CHECK(frozen.exposure_ev == defaults.exposure_ev && frozen.saturation == defaults.saturation);
		}
		auto mixed = durations.Resolve(defaults, scene, 2);
		CHECK(mixed.exposure_ev == 1 && mixed.saturation == .5f);
		scene.place.cell = 1;
		scene.locations.clear();
		CHECK(durations.Resolve(defaults, scene, 0).exposure_ev == 1);
		CHECK(durations.Resolve(defaults, scene, 1).exposure_ev == .5f);
		CHECK(durations.Resolve(defaults, scene, 1).exposure_ev == 0);
		scene.place = { 2, 2 };
		scene.locations = { "cell/0x2~a.esm" };
		CHECK(durations.Resolve(defaults, scene, 0).exposure_ev == 2);
		scene.place.region = 5;
		scene.locations.push_back("region/0x5~a.esm");
		CHECK(places.Resolve(defaults, scene, 0).exposure_ev == 1.5f);
		scene.place.region = 6;
		scene.locations.pop_back();
		CHECK(places.Resolve(defaults, scene, 2.5f).exposure_ev == .75f);
		scene.interior = true;
		CHECK(places.Resolve(defaults, scene, 0).exposure_ev == 0);
		scene.interior = false;
		SceneLayers timed(toml::parse(R"(
[cell."0x2~a.esm".Day]
exposure_ev = 2.0
)"));
		scene.hour = 0;
		CHECK(timed.Resolve(defaults, scene, 0).exposure_ev == 0);
		scene.hour = 12;
		CHECK(timed.Resolve(defaults, scene, 0).exposure_ev == 2);
		CHECK(!defaults.physical_lens && defaults.Diffraction && defaults.MaxSources == 8);
		FocusHistory history;
		history.Reset(camera.ManualFocusPlane);
		camera.FocusDistanceM = 6;
		history.Complete(1, 0.001f);
		CHECK(camera.LensFocus(history) == 1);
		camera.depth_of_field = true;
		history.Complete(3, 0.025f);
		history.Complete(2, 0.002f);
		history.Complete(4, std::numeric_limits<float>::quiet_NaN());
		CHECK(camera.LensFocus(history) == 25);
		camera.FollowGameCamera = false;
		CHECK(camera.LensFocus(history) == 6);
		camera.FollowGameCamera = true;
		camera.AutoFocus = false;
		history.Reset(4);
		CHECK(camera.LensFocus(history) == 4);
		CHECK(camera.ResolveOptics(2).blades == 10);
		camera.ApertureMode = 1;
		CHECK(camera.ResolveOptics(2).blades == 14);
		CHECK(camera.FNumber == 1.4f && camera.BokehBladeCount == 14);
		CHECK(!defaults.camera_exposure);
		camera.camera_exposure = 2;
		camera.auto_exposure = false;
		camera.TimeOfDayExposure = true;
		camera.AdaptArea = {};
		camera.FrameRate = 32;
		camera.HighlightShape = 7;
		camera.FollowGameCamera = true;
		CHECK(camera.ApertureShape() == 0);
		camera.FollowGameCamera = false;
		CHECK(camera.ApertureShape() == 7);
		camera.ISO = 400;
		camera.ExposureCompensationEV = 2;
		CHECK(camera.UsesHistogram() && !camera.UsesImageSpaceMeter(false));
		CHECK(camera.MotionScale() == 300);
		const auto manual = camera.CameraRange(2);
		CHECK(manual[0] == 6 && manual[1] == 6);
		const auto fixed = camera.ReadExposure(2, -1);
		CHECK(fixed.iso == 400 && fixed.ev100 == 6 && fixed.limit == 0);
		CHECK(std::abs(fixed.Gain() - 1.f / 76.8f) < 1e-6f);
		CHECK(std::abs(camera.kCameraTarget / std::exp2(manual[0] - 3) - 1.f / (1.2f * 64)) < 1e-6f);
		camera.camera_exposure = 1;
		camera.MinISO = 100;
		camera.MaxISO = 800;
		const auto automatic = camera.CameraRange(2);
		CHECK(automatic[0] == 7 && automatic[1] == 10);
		CHECK(camera.ReadExposure(2, -1).mode == 0);
		const auto metered = camera.ReadExposure(2, 32);
		CHECK(metered.iso == 400 && metered.ev100 == 6 && metered.limit == 0);
		const auto bright = camera.ReadExposure(2, 256);
		const auto dark = camera.ReadExposure(2, 0);
		CHECK(bright.iso == 100 && bright.limit == -1 && bright.ev100 == 8);
		CHECK(dark.iso == 800 && dark.limit == 1 && dark.ev100 == 5);
		camera.ShutterAngleDeg = 90;
		CHECK(camera.CameraRange(2)[0] == 8 && camera.MotionScale() == 150);
		camera.MaxISO = 25;
		cs::features::post_processing::Normalize(camera);
		CHECK(camera.MaxISO == camera.MinISO);
		camera.TransitionSpeed = 0.5f;
		CHECK(!defaults.focus_real_time);
		for (int rate : { 30, 60, 120 })
			CHECK(camera.FocusBlend(1.f / rate) == .5f);
		CHECK(camera.FocusBlend(0) == .5f);
		camera.focus_real_time = true;
		CHECK(camera.FocusBlend(0) == 0 && std::abs(camera.FocusBlend(1.f / 60) - 0.5f) < 1e-5f);
		for (int rate : { 30, 60, 120 }) {
			const float remaining = 1 - camera.FocusBlend(1.f / rate);
			CHECK(std::abs(std::pow(remaining, rate / 10) - 0.015625) < 1e-5);
		}
		CHECK(!defaults.TimeOfDayExposure);
		auto meter = defaults;
		CHECK(!meter.UsesImageSpaceMeter(false));
		meter.TimeOfDayExposure = true;
		CHECK(meter.UsesImageSpaceMeter(false));
		CHECK(!meter.UsesImageSpaceMeter(true));
		meter.histogram_strength = 0.0f;
		CHECK(!meter.UsesImageSpaceMeter(false));
		meter.histogram_strength = 1.0f;
		meter.auto_exposure = false;
		CHECK(!meter.UsesImageSpaceMeter(false));
		CHECK(defaults.MeterRange(false)[0] == -3.0f && defaults.MeterRange(false)[1] == 0.0f);
		CHECK(defaults.MeterRange(true)[0] == -4.0f && defaults.MeterRange(true)[1] == 0.0f);
		grade.section = { "features", "PostProcessing", "settings" };
		std::string error;
		CHECK(grade.Configure(GetRoot()["features"]["PostProcessing"].ref<toml::table>(), error));
		CHECK(grade.Get().use_gt7 && grade.Get().vignette && grade.Get().exposure_ev == 0.0f);
		{
			auto optics = grade.Prepare(toml::parse("depth_of_field = true\nFocusCoord = [0.125, 3.0]\nBokehBladeCount = 19\nGatherQuality = 1\ncamera = true\nFollowGameCamera = true\nLensFOV = 220.0\nborder = true\nDepthThreshold = 0.125\nlens_flare = true\nGhostModeInt = 2\nFlareBlurIterations = 5\nFlareThreshold = false\nFlareGhosts = false\nFlareBlur = false\nFlareResolution = 512\nGhostMask = 5\nGhostColor0 = [1.0, 0.5, 0.0, 0.75]\nghost_kernels = [0.5, 1, 2, 2, 1, 1, 1, 1]\nIntensity = 0.375\nPurkinjeStrength = 6.0\nGateFit = 1\nFilmbackPreset = 2\ntargetFocus = true\nLensIntensity = 3.0\nDiffraction = false\nnative_hdr = false\nenableAutoHDR = false\n"), Scope::kImmediate, Persist::kNow, error);
			CHECK(optics.has_value());
			if (!optics)
				return;
			std::array change{ std::move(*optics) };
			CHECK(ApplyPreparedLiveSettings(change));
			const auto s = grade.Get();
			CHECK(!defaults.depth_of_field && defaults.AutoFocus && defaults.UseAdaptiveGather);
			CHECK(s.depth_of_field && s.FocusCoord[0] == 0.125f && s.FocusCoord[1] == 1.0f);
			CHECK(s.BokehBladeCount == 16 && s.GatherQuality == 1);
			CHECK(s.GateFit == 1 && s.FilmbackPreset == 2 && s.targetFocus);
			CHECK(s.LensIntensity == 3 && !s.Diffraction && !s.native_hdr && !s.enableAutoHDR);
			CHECK(s.camera && s.FollowGameCamera && s.LensFOV == 160.0f && s.border && s.DepthThreshold == 0.125f);
			CHECK(!s.FlareThreshold && !s.FlareGhosts && !s.FlareBlur && s.FlareBlurIterations == 4);
			CHECK(s.GhostModeInt == 2 && s.FlareResolution == 512 && s.GhostMask == 5);
			CHECK(s.GhostColor0[3] == .75f && s.ghost_kernels[2] == 2);
			CHECK(s.lens_flare && s.Intensity == 0.375f && s.PurkinjeStrength == 5.0f);
		}
		CHECK(grade.Get().pivot > 0.0f && grade.Get().Anamorphism > 0.0f);
		CHECK(grade.Get().custom_bloom && grade.Get().auto_exposure);
		CHECK(!grade.Get().UsesHistogram() && defaults.UsesHistogram());
		CHECK(grade.Get().histogram_strength == 0.35f && grade.Get().ExposureCompensation == 0.0f);
		CHECK(grade.Get().Threshold == -1.0f && grade.Get().UpsampleRadius == 3.0f && grade.Get().BlendFactor == 0.009f);
		CHECK(grade.Get().MipBlendFactor[5] == 0.25f && grade.Get().MipBlendFactor[6] == 0.0f && grade.Get().MipBlendFactor[7] == 0.0f);
		CHECK(defaults.local_exposure && defaults.UsesLocalExposure());
		CHECK(defaults.Exposure == 0.7f && defaults.Strength == 1.0f && defaults.DetailStrength == 1.0f);
		CHECK(defaults.HighlightContrast == 0.75f && defaults.ShadowContrast == 0.8f);
		CHECK(defaults.BaseBlend == 0.6f && defaults.BlurredLuminanceKernelSize == 50.0f);
		CHECK(defaults.MiddleGreyBias == 0.0f && defaults.HighlightThreshold == 1.0f && defaults.ShadowThreshold == 1.0f);
		CHECK(defaults.HighlightThresholdStrength == 1.0f && defaults.ShadowThresholdStrength == 1.0f);
		auto controls = grade.Get();
		controls.AdaptArea = defaults.AdaptArea;
		CHECK(controls.UsesHistogram());
		controls.Strength = 0.0f;
		CHECK(!controls.UsesLocalExposure());
		controls.auto_exposure = false;
		CHECK(controls.UsesLocalExposure());
		controls.local_exposure = false;
		CHECK(!controls.UsesLocalExposure());
		controls = defaults;
		controls.histogram_strength = 0.0f;
		CHECK(!controls.UsesHistogram());
		controls.histogram_strength = 1.0f;
		CHECK(controls.UsesHistogram());
		controls.auto_exposure = false;
		CHECK(!controls.UsesHistogram());
		CHECK(grade.Get().MeterRange(false)[0] == -10.0f && grade.Get().MeterRange(false)[1] == 21.0f);
		CHECK(grade.Get().MeterRange(true) == defaults.InteriorAdaptationRange);
		CHECK(!grade.Prepare(toml::parse("currentTonemapper = 'unknown'"), Scope::kImmediate, Persist::kNow, error));
		error.clear();
		CHECK(!grade.Prepare(toml::parse("BaseBlend = 'bad'"), Scope::kImmediate, Persist::kNow, error));
		error.clear();
		CHECK(!grade.Prepare(toml::parse("InteriorAdaptationRange = [-4.0]"), Scope::kImmediate, Persist::kNow, error));
		error.clear();
		CHECK(grade.Get().AdaptArea[0] == 1.0f && grade.Get().AdaptArea[1] == 0.0f);
		CHECK(!grade.Prepare(toml::parse("MipBlendFactor = [0.1]"), Scope::kImmediate, Persist::kNow, error));
		error.clear();
		auto update = grade.Prepare(toml::parse("currentTonemapper = 'ACES'\ntonemapParams = [2, -1, 0, 0, 0, 0, 0, 0]\nInputMax = [0, 2, 3]\nLutPath = 'Data/grade.dds'\nlut_strength = 0.375\noklchColorMixer2 = [2, 4, -2]\nexposure_ev = -1.0\nvignette = false\nuse_gt7 = false\ncustom_bloom = false\nauto_exposure = false\nhistogram_strength = 1.0\nAdaptationRange = [4.0, -2.0]\nlocal_exposure = false\nStrength = 0.625\nMiddleGreyBias = -5.0\nDetailStrength = 2.5\nBlurredLuminanceKernelSize = 130.0\nShadowContrast = -0.4\nTimeOfDayExposure = true\nInteriorAdaptationRange = [2.0, -12.0]\nMipBlendFactor = [-1, 2, 1, 1, 1, 1, 1, 0.25]\n"), Scope::kImmediate, Persist::kNow, error);
		CHECK(update.has_value());
		if (!update)
			return;
		std::array edits{ std::move(*update) };
		CHECK(ApplyPreparedLiveSettings(edits));
		CHECK(grade.Get().exposure_ev == -1.0f && !grade.Get().use_gt7 && !grade.Get().vignette);
		const auto saved = LoadFile(a_path).table;
		CHECK(!grade.Get().custom_bloom && !grade.Get().auto_exposure);
		CHECK(grade.Get().MipBlendFactor[0] == 0.0f && grade.Get().MipBlendFactor[1] == 1.0f);
		const auto stored = saved["features"]["PostProcessing"]["settings"];
		CHECK(stored["currentTonemapper"].value<std::string>() == "ACES");
		CHECK(grade.Get().tonemapParams[1] == 0.0001f && grade.Get().tonemapParams[0] == 2.0f);
		CHECK(stored["LutPath"].value<std::string>() == "Data/grade.dds");
		CHECK(stored["lut_strength"].value<double>() == 0.375);
		CHECK(grade.Get().InputMax[0] == 1.f && grade.Get().InputMax[1] == 2.f);
		CHECK(grade.Get().oklchColorMixer2[1] == 3.f && grade.Get().oklchColorMixer2[2] == -1.f);
		CHECK(stored["auto_exposure"].value<bool>() == false && stored["custom_bloom"].value<bool>() == false);
		CHECK(stored["AdaptationRange"][0].value<double>() == -2.0 && stored["AdaptationRange"][1].value<double>() == 4.0);
		CHECK(grade.Get().TimeOfDayExposure && stored["TimeOfDayExposure"].value<bool>() == true);
		CHECK(grade.Get().MeterRange(true)[0] == -10.0f && grade.Get().MeterRange(true)[1] == 2.0f);
		CHECK(stored["InteriorAdaptationRange"][0].value<double>() == -10.0 && stored["InteriorAdaptationRange"][1].value<double>() == 2.0);
		CHECK(stored["histogram_strength"].value<double>() == 1.0);
		CHECK(!grade.Get().UsesLocalExposure() && stored["local_exposure"].value<bool>() == false);
		CHECK(grade.Get().Strength == 0.625f && stored["Strength"].value<double>() == 0.625);
		CHECK(grade.Get().MiddleGreyBias == -4.0f && grade.Get().DetailStrength == 2.0f);
		CHECK(grade.Get().BlurredLuminanceKernelSize == 100.0f && grade.Get().ShadowContrast == 0.0f);
		CHECK(stored["MipBlendFactor"][7].value<double>() == 0.25);
		CHECK(saved["features"]["PostProcessing"]["load"].value<bool>() == true);
		CHECK(saved["features"]["PostProcessing"]["settings"]["exposure_ev"].value<double>() == -1.0);
		CHECK(saved["features"]["PostProcessing"]["settings"]["use_gt7"].value<bool>() == false);
	}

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
		TestFieldList();
		TestRegistry(registry);
		TestDocument(registry, directory / "settings.toml");
		TestInvalidDocument(registry, directory / "invalid.toml");
		TestExternalEdits(registry, directory / "external.toml");
		TestSettingsTransactions(registry, directory / "transactions.toml");
		TestSceneOverrides(registry, directory / "weather.toml");
		TestSceneGrades();
		TestPostProcessing(registry, directory / "post-processing.toml");
		TestSceneFiles(registry, directory / "PostProcessing");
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
