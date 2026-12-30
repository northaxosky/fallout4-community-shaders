#include "Authoring/LightAuthoring.h"
#include "CloudShadowsSettings.h"
#include "DynamicCubemapsSettings.h"
#include "Effects11Settings.h"
#include "ExtendedMaterialsSettings.h"
#include "FeatureState.h"
#include "FrameGenerationSettings.h"
#include "GradingData.h"
#include "HDRDisplaySettings.h"
#include "HairSpecularSettings.h"
#include "ImageBasedLightingSettings.h"
#include "LODBlendingSettings.h"
#include "LightLimitFixSettings.h"
#include "NativeAO.h"
#include "PerformanceOverlaySettings.h"
#include "PostProcessingSettings.h"
#include "Render/TemporalRenderSettings.h"
#include "RenderDocSettings.h"
#include "SceneEdits.h"
#include "ScreenSpaceGISettings.h"
#include "ScreenSpaceShadowsSettings.h"
#include "ScreenshotSettings.h"
#include "Settings/FeatureConfig.h"
#include "Settings/FeatureKeys.h"
#include "Settings/LiveSettings.h"
#include "Settings/SettingsRegistry.h"
#include "SkySyncSettings.h"
#include "SkylightingSettings.h"
#include "SubsurfaceScatteringSettings.h"
#include "TerrainVariationSettings.h"
#include "VanillaPBRSettings.h"
#include "WaterEffectsSettings.h"
#include "World/WeatherVariableRegistry.h"
#include <limits>

#include "Check.h"
#include <filesystem>
#include <fstream>

#include <iostream>
#include <set>
#include <sstream>

namespace
{

	using namespace cs::settings;
	using namespace cs::feature_config;

	Registry BuildFullRegistry()
	{
		using namespace cs::features;
		auto registry = BuildCoreRegistry();
		const std::array features{
			std::pair{ "ScreenSpaceGI", MakeSchemaView(ssgi_settings::kSchema) },
			std::pair{ "SubsurfaceScattering", MakeSchemaView(subsurface_scattering::kSchema) },
			std::pair{ "HairSpecular", MakeSchemaView(hair_specular::kSchema) },
			std::pair{ "Skylighting", MakeSchemaView(skylighting::kSchema) },
			std::pair{ "LightLimitFix", MakeSchemaView(light_limit_fix::kSchema) },
			std::pair{ "VanillaPBR", MakeSchemaView(vanilla_pbr::kSchema) },
			std::pair{ "DynamicCubemaps", MakeSchemaView(dynamic_cubemaps::kSchema) },
			std::pair{ "ImageBasedLighting", MakeSchemaView(image_based_lighting::kSchema) },
			std::pair{ "WaterEffects", MakeSchemaView(water_effects::kSchema) },
			std::pair{ "UnifiedWater", SchemaView{} },
			std::pair{ "ScreenSpaceShadows", MakeSchemaView(sss_settings::kSchema) },
			std::pair{ "TerrainShadows", SchemaView{} },
			std::pair{ "SkySync", MakeSchemaView(sky_sync::kSchema) },
			std::pair{ "VolumetricShadows", SchemaView{} },
			std::pair{ "CloudShadows", MakeSchemaView(cloud_shadows::kSchema) },
			std::pair{ "LODBlending", MakeSchemaView(lod_blending::kSchema) },
			std::pair{ "TerrainVariation", MakeSchemaView(terrain_variation::kSchema) },
			std::pair{ "TerrainBlending", SchemaView{} },
			std::pair{ "GrassCollision", SchemaView{} },
			std::pair{ "ExtendedMaterials", MakeSchemaView(extended_materials::kSchema) },
			std::pair{ "ShaderFixes", SchemaView{} },
			std::pair{ "MotionVectorFixes", SchemaView{} },
			std::pair{ "Upscaling", MakeSchemaView(cs::render::temporal::kSchema) },
			std::pair{ "FrameGeneration", MakeSchemaView(frame_generation::kSchema) },
			std::pair{ "HDRDisplay", MakeSchemaView(hdr_display::kSchema) },
			std::pair{ "Effects11", MakeSchemaView(effects::kSchema) },
			std::pair{ "PostProcessing", MakeSchemaView(post_processing::kSchema) },
			std::pair{ "PerformanceOverlay", MakeSchemaView(performance_overlay::kSchema) },
			std::pair{ "RenderDoc", MakeSchemaView(renderdoc_settings::kSchema) },
			std::pair{ "Screenshot", MakeSchemaView(screenshot_settings::kSchema) },
			std::pair{ "RemoteControl", SchemaView{} },
			std::pair{ "CSEditor", SchemaView{} }
		};
		CHECK(features.size() == kAllFeatureKeys.size());
		// Mirrors Feature::SupportsEnableToggle, DefaultEnabled and DefaultLoaded.
		const auto enabledDefault = [](std::string_view a_key) -> std::optional<bool> {
			for (const auto optOut : { "LightLimitFix", "ShaderFixes", "Upscaling", "FrameGeneration", "HDRDisplay", "PerformanceOverlay", "RenderDoc", "Screenshot", "CSEditor" }) {
				if (a_key == optOut)
					return std::nullopt;
			}
			return a_key != "ImageBasedLighting";
		};
		const cs::weather::VariableRegistry iblWeather{ image_based_lighting::kWeatherSchema, image_based_lighting::kWeatherVariables };
		const post_processing::WeatherGrades postWeather{ post_processing::kSchema, post_processing::kWeatherVariables };
		for (const auto& [key, schema] : features) {
			AddFeatureSections(
				registry, key, schema, std::string_view(key) == "ShaderFixes",
				std::string_view(key) == "ImageBasedLighting" ? iblWeather.Entry() :
				std::string_view(key) == "PostProcessing"     ? postWeather.Entry() :
																SchemaView{},
				enabledDefault(key));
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
		CHECK(activeFeature && ParseActivation("ScreenSpaceShadows", *activeFeature));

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
		WriteFile(a_path, "[features.ImageBasedLighting.weather]\nClear = { SkyIBLScale = 2.0 }\nFoggy = { SkyIBLScale = 5.0 }\n");
		CHECK(InitializeAt(a_path, a_registry).error.empty());
		const auto rewritten = LoadFile(a_path).table;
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
	void TestWeatherProfiles(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		namespace ibl = cs::features::image_based_lighting;
		using Profiles = cs::weather::VariableRegistry<std::remove_cv_t<decltype(ibl::kWeatherSchema)>>;
		// A bad value, key or entry drops alone instead of failing the feature.
		WriteFile(a_path, "[features.ImageBasedLighting.weather]\n\"0x1~Fallout4.esm\" = { __enabled = true, SkyIBLScale = 2.0, EnvIBLScale = 'high', SkyIBLScal = 2.0 }\n\"0x2~Fallout4.esm\" = 1\n");
		const auto loaded = InitializeAt(a_path, a_registry);
		CHECK(loaded.error.empty() && loaded.warnings.size() == 3);
		std::string error;
		Profiles edited{ ibl::kWeatherSchema, ibl::kWeatherVariables };
		CHECK(edited.Configure(LoadFile(a_path).table["features"]["ImageBasedLighting"]["weather"].node(), error));
		CHECK(edited.IsActive("0x1~fallout4.esm"));

		const auto profile = toml::parse("__enabled = true\nEnvIBLScale = 0.5\n");
		CHECK(edited.Set("0x2A~DLCCoast.esm", &profile, error));
		const auto invalid = toml::parse("DALCMode = 1\n");
		CHECK(!edited.Set("0x2a~dlccoast.esm", &invalid, error));
		const auto disabled = toml::parse("__enabled = false\nSkyIBLScale = 3.0\n");
		CHECK(edited.Set("0x1~fallout4.esm", &disabled, error));
		CHECK(!edited.IsActive("0x1~fallout4.esm"));

		constexpr std::array path{
			std::string_view("features"), std::string_view("ImageBasedLighting"), std::string_view("weather")
		};
		CHECK(UpdateOwnedSettings(path, edited.Serialize()));
		Profiles reloaded{ ibl::kWeatherSchema, ibl::kWeatherVariables };
		CHECK(reloaded.Configure(LoadFile(a_path).table["features"]["ImageBasedLighting"]["weather"].node(), error));
		CHECK(reloaded.Serialize() == edited.Serialize());

		CHECK(reloaded.Set("0x2a~dlccoast.esm", nullptr, error));
		CHECK(!reloaded.Get("0x2a~dlccoast.esm"));
	}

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
		WeatherGrades weather{ kSchema, kWeatherVariables };
		const auto profile = toml::parse("__enabled = true\nexposure_ev = 2.0\nsaturation = 1.0\n");
		std::string error;
		CHECK(weather.Set("0x1~A.esm", &profile, error));
		const auto changed = weather.Revision();
		const auto bad = toml::parse("physical_lens = true\n");
		CHECK(!weather.Set("0x1~A.esm", &bad, error) && weather.Revision() == changed);
		constexpr std::array path{ std::string_view("features"), std::string_view("PostProcessing"), std::string_view("weather") };
		CHECK(UpdateOwnedSettings(path, weather.Serialize()));
		const auto stored = LoadFile(config);
		const auto section = stored.table["features"]["PostProcessing"];
		CHECK(section["settings"]["exposure_ev"].value<double>() == .75);
		WeatherGrades restart{ kSchema, kWeatherVariables };
		CHECK(restart.Configure(section["weather"].node(), error));
		CHECK(restart.Serialize() == weather.Serialize());
		layers->SetWeather(restart.Serialize());
		CHECK(layers->Resolve(base, c, 0).exposure_ev == 2);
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
		CHECK(restart.Set(c.weather, nullptr, error));
		layers->SetWeather(restart.Serialize());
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

	void TestInvalidDocument(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		const std::string invalid = "[features.ScreenSpaceShadows\nload = true\n";
		WriteFile(a_path, invalid);
		const auto loaded = InitializeAt(a_path, a_registry);
		CHECK(loaded.status == FileLoadStatus::kParseError);
		CHECK(!ParseActivation("ScreenSpaceShadows", *loaded.root["features"]["ScreenSpaceShadows"].as_table()));
		constexpr std::array path{ std::string_view("logging") };
		CHECK(!UpdateOwnedSettings(path, toml::parse("level = 'debug'")));
		CHECK(ReadFile(a_path) == invalid);
	}

	// A missing load key takes the registered default; opt-outs persist.
	void TestLoadDefault(const std::filesystem::path& a_path)
	{
		auto registry = BuildCoreRegistry();
		AddFeatureSections(registry, "OnByDefault", {}, true);
		AddFeatureSections(registry, "OffByDefault", {}, false);
		CHECK(InitializeAt(a_path, registry).error.empty());
		CHECK(LoadsAtStartup("OnByDefault"));
		CHECK(!LoadsAtStartup("OffByDefault"));
		CHECK(ReadFile(a_path).find("# load = true\n") != std::string::npos);

		CHECK(UpdateFeatureLoad("OnByDefault", false));
		CHECK(LoadFile(a_path).table["features"]["OnByDefault"]["load"].value<bool>() == false);
		CHECK(InitializeAt(a_path, registry).error.empty());
		CHECK(!LoadsAtStartup("OnByDefault"));

		CHECK(UpdateFeatureLoad("OnByDefault", true));
		CHECK(!LoadFile(a_path).table["features"]["OnByDefault"].as_table()->contains("load"));
		CHECK(LoadsAtStartup("OnByDefault"));
	}

	// Writes merge onto the file and refuse a broken one.
	void TestExternalEdits(const Registry& a_registry, const std::filesystem::path& a_path)
	{
		CHECK(InitializeAt(a_path, a_registry).error.empty());
		WriteFile(a_path, "[features.ScreenSpaceShadows]\nload = true\n[logging]\nlevel = 'debug'\n");
		constexpr std::array path{ std::string_view("preset") };
		CHECK(UpdateOwnedSettings(path, toml::parse("active = 'user'\n")));
		const auto merged = LoadFile(a_path).table;
		CHECK(merged["features"]["ScreenSpaceShadows"]["load"].value<bool>() == true);
		CHECK(merged["logging"]["level"].value<std::string>() == "debug");
		CHECK(merged["preset"]["active"].value<std::string>() == "user");

		const std::string broken = "[preset\nactive = 'x'\n";
		WriteFile(a_path, broken);
		CHECK(!UpdateOwnedSettings(path, toml::parse("active = 'other'\n")));
		CHECK(ReadFile(a_path) == broken);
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
)" }) {
			CHECK(!ParseLightDefinitions(toml::parse(invalid), definitions, error));
			CHECK(definitions.size() == 2);
		}

		// A bad document is rejected alone; the rest still load.
		std::filesystem::create_directories(a_directory);
		WriteFile(a_directory / "a.toml", "[[lights]]\nplugin = \"Test.esm\"\nform_id = 0x800\n");
		WriteFile(a_directory / "b.toml", "[[lights]]\nplugin = \"Test.esm\"\nform_id = 0x801\nradius = 300\n");
		WriteFile(a_directory / "c.toml", "[[lights]\n");
		WriteFile(a_directory / "d.toml", "[[references]]\nplugin = \"Test.esm\"\nform_id = 0x802\n");
		LightDocuments documents;
		CHECK(LoadLightDefinitions(a_directory, documents, error));
		CHECK(documents.definitions.size() == 2);
		CHECK(documents.rejected.size() == 2);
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
		TestNativeAO();
		TestFeatureSwitch();
		TestEffectPasses();
		TestSceneGrades();
		TestPostProcessing(registry, directory / "post-processing.toml");
		TestWeatherProfiles(registry, directory / "weather.toml");
		TestSceneFiles(registry, directory / "PostProcessing");
		TestLoadDefault(directory / "load-default.toml");
		TestLightAuthoring(directory / "Lights");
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
