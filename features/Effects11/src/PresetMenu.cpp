#include "PresetMenu.h"

#include "Host.h"

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <cmath>

namespace cs::features::effects
{
	namespace
	{
		void DrawControl(Control& control, const std::string& file, Editor& editor, const std::string& weather)
		{
			if (control.hidden || (!weather.empty() && control.separation.empty()))
				return;
			if (control.readOnly && control.type == D3D_SVT_INT && control.low == control.high) {
				if (control.name.find_first_not_of("|=- ") != std::string::npos)
					dmui::ui::Text("%s", control.name.c_str());
				return;
			}
			auto* var = control.variable;
			const auto label = std::format("{}{}##{}-{}", control.name, control.compileTime ? " (recompile)" : "", file, control.key);
			bool edited = false;
			Vector values{};
			unsigned mask = 0;
			dmui::ui::BeginDisabled(control.readOnly);
			if (control.type == D3D_SVT_BOOL) {
				bool value{};
				if (SUCCEEDED(var->AsScalar()->GetBool(&value)) && dmui::ui::Checkbox(label.c_str(), &value))
					edited = SUCCEEDED(var->AsScalar()->SetBool(value));
			} else if (control.type == D3D_SVT_INT) {
				int value{};
				if (SUCCEEDED(var->AsScalar()->GetInt(&value))) {
					if (control.options.empty()) {
						const int low = static_cast<int>(control.low);
						const int high = static_cast<int>(control.high);
						edited = dmui::ui::DragScalar(label.c_str(), &value, 1.0f, &low, &high);
					} else {
						const auto index = static_cast<std::size_t>(value);
						const char* preview = index < control.options.size() ? control.options[index].c_str() : "Custom";
						if (dmui::ui::BeginCombo(label.c_str(), preview)) {
							for (std::size_t i = 0; i < control.options.size(); ++i) {
								if (dmui::ui::Selectable(control.options[i].c_str(), i == index)) {
									value = static_cast<int>(i);
									edited = true;
								}
							}
							dmui::ui::EndCombo();
						}
					}
					if (edited)
						edited = SUCCEEDED(var->AsScalar()->SetInt(value));
				}
			} else {
				const bool separated = !control.separation.empty();
				if (separated)
					values = editor.EditValue(control, file, weather);
				else if (FAILED(var->GetRawValue(values.data(), 0, 4 * control.columns))) {
					dmui::ui::EndDisabled();
					return;
				}
				for (UINT c = 0; c < control.columns; ++c) {
					const auto component = control.columns == 1 ? label :
					                                              std::format("{} {}##{}-{}-{}", control.name, "xyzw"[c], file, control.key, c);
					if (dmui::ui::DragScalar(component.c_str(), &values[c], control.step, &control.low, &control.high))
						mask |= 1u << c;
				}
				if (mask && !separated && FAILED(var->SetRawValue(values.data(), 0, 4 * control.columns)))
					mask = 0;
			}
			dmui::ui::EndDisabled();
			if (mask)
				control.StoreVector(editor.draft, weather.empty() ? file : weather + "." + file, values, mask);
			else if (edited)
				control.Store(editor.draft, file);
		}

		void DrawStage(Stage& stage, Editor& editor, const std::string& weather)
		{
			if (!weather.empty() && std::ranges::none_of(stage.controls, [](const Control& c) { return !c.hidden && !c.separation.empty(); }))
				return;
			if (!dmui::ui::CollapsingHeader(stage.file.c_str()))
				return;
			auto& choices = stage.choices;
			if (weather.empty() && stage.showTechniques && choices.size() > 1 &&
				dmui::ui::BeginCombo((stage.techniqueLabel + "##" + stage.file).c_str(), choices[stage.selected].name.c_str())) {
				for (std::size_t i = 0; i < choices.size(); ++i) {
					if (dmui::ui::Selectable(choices[i].name.c_str(), i == stage.selected)) {
						stage.selected = i;
						editor.draft.Set(stage.file, "TECHNIQUE", std::to_string(i + 1));
					}
				}
				dmui::ui::EndCombo();
			}
			for (auto& control : stage.controls)
				DrawControl(control, stage.file, editor, weather);
		}

		void Amounts(Editor& editor, const std::string& weather)
		{
			const auto* local = weather.empty() ? nullptr : &editor.weather.at(weather).values;
			struct Setting
			{
				const char* section;
				const char* prefix;
				const char* title;
				float fallback;
				float low = 0;
				float high = 10;
			};
			constexpr Setting settings[]{
				{ "bloom", "Amount", "Bloom amount", 0.1f },
				{ "lens", "Amount", "Lens amount", 1.0f },
				{ "gamelensflare", "Intensity", "Game lens flare intensity", 1, 0, 30000 },
				{ "environment", "AmbientLightingIntensity", "Ambient lighting intensity", 1, 0, 30000 },
				{ "environment", "AmbientLightingDesaturation", "Ambient desaturation", 0, -1, 1 },
				{ "environment", "SkyAmbientTopIntensity", "Upper sky ambient", 0, 0, 30000 },
				{ "environment", "SkyAmbientBottomIntensity", "Lower sky ambient", 0, 0, 30000 },
				{ "environment", "SpecularAmountMultiplier", "Specular amount", 1, 0, 30000 },
				{ "environment", "SpecularPowerMultiplier", "Specular power", 1, 0, 100 },
				{ "skylighting", "AmbientMinLevel", "Minimum ambient light", 0, 0, 1 },
				{ "environment", "PointLightingIntensity", "Point light intensity", 1, 0, 30000 },
				{ "environment", "PointLightingCurve", "Point light curve", 1, 0.1f, 4 },
				{ "environment", "PointLightingDesaturation", "Point light desaturation", 0, -1, 1 },
				{ "environment", "DirectLightingIntensity", "Direct lighting intensity", 1, 0, 30000 },
				{ "environment", "DirectLightingCurve", "Direct lighting curve", 1, 0.1f, 8 },
				{ "environment", "DirectLightingDesaturation", "Direct lighting desaturation", 0, -1, 1 },
				{ "environment", "DirectLightingColorFilterAmount", "Direct lighting filter amount", 0, 0, 1 },
				{ "environment", "FogColorMultiplier", "Fog colour multiplier", 1, 0, 30000 },
				{ "environment", "FogColorCurve", "Fog colour curve", 1, 0, 8 },
				{ "environment", "FogAmountMultiplier", "Fog amount", 1 },
				{ "environment", "FogCurveMultiplier", "Fog power multiplier", 1 },
				{ "environment", "FogColorFilterAmount", "Fog filter amount", 0, 0, 1 },
				{ "fog", "DistanceFade", "Fog distance fade", 1 },
				{ "fog", "VerticalFade", "Fog height fade", 1 },
				{ "fog", "DistanceColorMultiplier", "Distance fog colour", 1, 0, 30000 },
				{ "fog", "VerticalColorMultiplier", "Height fog colour", 1, 0, 30000 },
				{ "fog", "SunIntensity", "Fog sun intensity", 1, 0, 30000 },
				{ "fog", "SunDesaturation", "Fog sun desaturation", 0, -1, 1 },
				{ "sky", "GradientIntensity", "Sky gradient intensity", 1, 0, 30000 },
				{ "sky", "GradientDesaturation", "Sky gradient desaturation", 0, -1, 1 },
				{ "sky", "StarsIntensity", "Star intensity", 1, 0, 30000 },
				{ "sky", "StarsCurve", "Star curve", 1, 1, 4 },
				{ "water", "Brightness", "Water brightness", 1 },
				{ "water", "WavesAmplitude", "Wave amplitude", 1.0f },
				{ "sky", "SunIntensity", "Sun intensity", 1, 0, 30000 },
				{ "sky", "SunDesaturation", "Sun desaturation", 0, -1, 1 },
				{ "sky", "MoonIntensity", "Moon intensity", 1, 0, 30000 },
				{ "sky", "MoonCurve", "Moon curve", 1, 1, 3 },
				{ "sky", "MoonDesaturation", "Moon desaturation", 0, -1, 1 },
				{ "sky", "ProceduralGradientWeightCurve", "Procedural gradient curve", 4, 1, 32 },
				{ "sunglare", "GlowIntensity", "Sun glare", 1, 0, 1000 },
				{ "proceduralsun", "GlowIntensity", "Procedural sun glow", 0.4f, 0, 30000 },
				{ "proceduralsun", "GlowCurve", "Procedural sun glow curve", 10, 0, 100 },
				{ "sky", "CloudsEdgeMoonMultiplier", "Moon edge multiplier", 2, 0, 100 },
				{ "sky", "CloudsIntensity", "Cloud intensity", 1, 0, 30000 },
				{ "sky", "CloudsCurve", "Cloud curve", 1, 0.1f, 8 },
				{ "sky", "CloudsDesaturation", "Cloud desaturation", 0, -1, 1 },
				{ "sky", "CloudsOpacity", "Cloud opacity", 1, 0, 5 },
				{ "sky", "CloudsVertexAlphaBoost", "Cloud alpha boost", 0, 0, 2 },
				{ "sky", "CloudsEdgeIntensity", "Cloud edge intensity", 0, 0, 30000 }
			};
			const auto draw = [&](const Setting& setting, bool color = false) {
				const auto& [category, prefix, title, fallback, low, high] = setting;
				const auto section = local ? weather + "." + category : std::string(category);
				const auto label = std::format("{} ({})", title, local ? weather : "base");
				if (!dmui::ui::CollapsingHeader(label.c_str()))
					return;
				for (const auto* key : { "IgnoreWeatherSystem", "IgnoreWeatherSystemInterior" }) {
					const bool interior = std::string_view(key) == "IgnoreWeatherSystemInterior";
					bool ignore = editor.draft.Flag(category, key, editor.source.Flag(category, key, interior));
					const auto text = interior ? "Use base amounts indoors" : "Use base amounts outdoors";
					if (dmui::ui::Checkbox(std::format("{}##{}-{}", text, category, prefix).c_str(), &ignore))
						editor.draft.Set(category, key, ignore ? "true" : "false");
				}
				for (const auto* period : { "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night", "InteriorDay", "InteriorNight" }) {
					const auto key = std::string(prefix) + period;
					if (color) {
						const auto general = editor.source.Filter(category, prefix, { 1, 1, 1 });
						const auto base = editor.source.Filter(category, key, editor.draft.Filter(category, prefix, general));
						auto rgb = editor.draft.Filter(category, key, base);
						if (local) {
							const auto value = local->Filter(category, prefix, rgb);
							rgb = editor.draft.Filter(section, key, local->Filter(category, key, editor.draft.Filter(section, prefix, value)));
						}
						bool edited = false;
						for (std::size_t i = 0; i < rgb.size(); ++i) {
							const auto channel = std::format("{} {}##{}-{}", period, "RGB"[i], section, prefix);
							edited |= dmui::ui::DragScalar(channel.c_str(), &rgb[i], 0.01f, &low, &high);
						}
						if (edited)
							editor.draft.Set(section, key, std::format("{}, {}, {}", rgb[0], rgb[1], rgb[2]));
						continue;
					}
					const float base = editor.source.Number(category, key, editor.source.Number(category, prefix, fallback));
					float value = editor.draft.Number(category, key, base);
					if (local)
						value = editor.draft.Number(section, key, local->Number(category, key, local->Number(category, prefix, value)));
					if (dmui::ui::DragScalar(std::format("{}##{}-{}", period, section, prefix).c_str(), &value, 0.01f, &low, &high))
						editor.draft.Set(section, key, std::format("{}", std::clamp(value, low, high)));
				}
			};
			for (const auto& setting : settings)
				draw(setting);
			if (dmui::ui::CollapsingHeader(local ? "Weather lighting and effects" : "Base lighting and effects")) {
				draw({ "imagebasedlighting", "MultiplicativeAmount", "Sky cubemap intensity", 0 });
				draw({ "cloudshadows", "Amount", "Cloud shadow amount", 0.5f, 0, 4 });
				draw({ "cloudshadows", "Opacity", "Forced cloud shadow opacity", 0.5f, 0, 4 });
				constexpr MaterialSettings defaults{};
				for (const auto& field : kMaterialFields)
					draw({ field.section, field.key, field.label, defaults.*field.value, field.low, field.high });
				draw({ "gamevolumetricrays", "ColorFilter", "Godray colour", 1, 0, 30000 }, true);
				draw({ "rain", "ColorFilter", "Rain colour", 1, 0, 30000 }, true);
				draw({ "volumetricfog", "ColorFilter", "Fog volume colour", 1, 0, 30000 }, true);
			}
			if (dmui::ui::CollapsingHeader(local ? "Weather sky gradient" : "Base sky gradient")) {
				for (const auto& keys : kGradientKeys) {
					draw({ "sky", keys.intensity, keys.intensity, 1, 0, 30000 });
					draw({ "sky", keys.curve, keys.curve, 1, 0.1f, 8 });
					draw({ "sky", keys.filter, keys.filter, 1, 0, 30000 }, true);
				}
			}
			if (dmui::ui::CollapsingHeader(local ? "Weather colour filters" : "Base colour filters")) {
				draw({ "environment", "DirectLightingColorFilter", "Direct light", 1, 0, 30000 }, true);
				draw({ "environment", "FogColorFilter", "Fog", 1, 0, 30000 }, true);
				draw({ "fog", "SunColorFilter", "Fog sunlight", 1, 0, 30000 }, true);
				draw({ "sky", "SunColorFilter", "Sun", 1, 0, 30000 }, true);
				draw({ "sky", "MoonColorFilter", "Moon", 1, 0, 30000 }, true);
				draw({ "sky", "CloudsColorFilter", "Cloud", 1, 0, 30000 }, true);
				draw({ "skyscattering", "ScatteringColor", "Scattering", 1, 0, 30000 }, true);
			}
			if (dmui::ui::CollapsingHeader(local ? "Weather scattering" : "Base scattering")) {
				constexpr Scattering defaults{};
				for (const auto& field : kScatteringFields)
					draw({ "skyscattering", field.key, field.key, defaults.*field.value, field.low, field.high });
			}
		}
	}

	void DrawPresetMenu(Editor& a_editor, std::string& a_weather)
	{
		const auto flag = [&](const char* section, const char* key, bool fallback = false) {
			bool enabled = a_editor.draft.Flag(section, key, a_editor.source.Flag(section, key, fallback));
			const auto label = std::string_view(key) == "Enable" ? std::format("Enable {} controls", section) : std::string(key);
			if (dmui::ui::Checkbox(label.c_str(), &enabled))
				a_editor.draft.Set(section, key, enabled ? "true" : "false");
			return enabled;
		};
		const auto number = [&](const char* section, const char* key, float initial, float low, float high) {
			float value = a_editor.draft.Number(section, key, a_editor.source.Number(section, key, initial));
			if (dmui::ui::DragScalar(key, &value, 0.01f, &low, &high))
				a_editor.draft.Set(section, key, std::format("{}", std::clamp(value, low, high)));
		};
		const auto grade = [&](const char* section, const char* key, const char* title) {
			const auto quality = a_editor.draft.Number(section, key, a_editor.source.Number(section, key, -1));
			constexpr const char* levels[]{ "High", "Medium", "Low" };
			const auto level = quality >= 0 && quality <= 2 && std::floor(quality) == quality ? static_cast<int>(quality) : -1;
			if (dmui::ui::BeginCombo(title, level < 0 ? "Default" : levels[level])) {
				for (int i = -1; i <= 2; ++i)
					if (dmui::ui::Selectable(i < 0 ? "Default" : levels[i], level == i))
						a_editor.draft.Set(section, key, std::to_string(i));
				dmui::ui::EndCombo();
			}
		};
		if (dmui::ui::CollapsingHeader("Effects")) {
			flag("GLOBAL", "UseEffect");
			if (a_editor.root.lexically_normal() == ".") {
				bool external = a_editor.draft.Flag("Effects11", "UseExtenderCompiler");
				if (dmui::ui::Checkbox("Use ENB Extender for supported game-folder effects", &external))
					a_editor.draft.Set("Effects11", "UseExtenderCompiler", external ? "true" : "false");
			}
			flag("EFFECT", "UseOriginalColorFilter", true);
			flag("EFFECT", "UseOriginalObjectsProcessing");
			flag("EFFECT", "EnableDithering");
			for (const auto* name : { "UseOriginalPostProcessing", "EnablePrepass", "EnableDepthOfField", "DisableGameDepthOfField",
					 "UseOriginalBloom", "EnableBloom", "EnableLens", "UseOriginalAdaptation", "EnableAdaptation", "EnablePostPassShader" })
				flag("EFFECT", name);
			flag("WEATHER", "EnableMultipleWeathers");
			flag("WEATHER", "EnableLocationWeather");
		}
		if (dmui::ui::CollapsingHeader("Lighting")) {
			flag("GAMEVOLUMETRICRAYS", "ApplyFilter");
			flag("EFFECT", "EnablePuddleReflections", true);
			if (flag("EFFECT", "EnableReflections", true))
				grade("REFLECTIONS", "Quality", "Reflection filtering");
			if (flag("EFFECT", "EnableComplexParallax"))
				grade("COMPLEXPARALLAX", "Quality", "Parallax quality");
			if (flag("EFFECT", "EnableDetailedShadow")) {
				grade("SHADOW", "DetailedShadowQuality", "Shadow quality");
				flag("SHADOW", "DetailedShadowFirstPersonModels");
			}
			flag("EFFECT", "EnableSkylighting");
			flag("EFFECT", "EnableSkyAmbientCalculation");
			flag("EFFECT", "EnableImageBasedLighting");
			if (flag("EFFECT", "EnableCloudShadows")) {
				flag("CLOUDSHADOWS", "ForceOpacity");
				flag("CLOUDSHADOWS", "EnableAtNight", true);
			}
			if (flag("EFFECT", "EnableSSAO")) {
				flag("SSAO_SSIL", "EnableExterior", true);
				flag("SSAO_SSIL", "EnableInterior", true);
				flag("SSAO_SSIL", "UseIndirectLighting");
				flag("SSAO_SSIL", "UseSelfIntersecting", true);
				flag("SSAO_SSIL", "UseComplexAmbientOcclusion", true);
				flag("SSAO_SSIL", "EnableComplexFilter");
				grade("SSAO_SSIL", "SamplingQuality", "Sampling quality");
				grade("SSAO_SSIL", "FilterBluriness", "Filter sharpness");
				number("SSAO_SSIL", "SamplingRange", 1, 0, 1);
				constexpr auto section = "SSAO_SSIL";
				const auto resolution = [&](const char* scaleKey, const char* title) {
					const float scale = a_editor.draft.Number(section, scaleKey, a_editor.source.Number(section, scaleKey, 0));
					const auto label = [](float value) {
						if (value == 1.f)
							return "Full";
						if (value == 0.5f)
							return "Half";
						return value == 0.25f ? "Quarter" : "Use CS resolution";
					};
					if (dmui::ui::BeginCombo(title, label(scale))) {
						for (float value : { 0.f, 1.f, 0.5f, 0.25f })
							if (dmui::ui::Selectable(label(value), scale == value))
								a_editor.draft.Set(section, scaleKey, std::format("{}", value));
						dmui::ui::EndCombo();
					}
				};
				resolution("ResolutionScale", "Occlusion resolution");
				resolution("SourceTexturesScale", "Source texture resolution");
				const auto mixing = [&](const char* setting, const char* title, float fallback) {
					const float value = a_editor.draft.Number(section, setting, a_editor.source.Number(section, setting, fallback));
					bool combined = value == 2;
					if (dmui::ui::Checkbox(title, &combined))
						a_editor.draft.Set(section, setting, combined ? "2" : "0");
					return combined ? 2.f : 0.f;
				};
				const float mode = mixing("AOMixingType", "Combined occlusion", 0);
				mixing("AOMixingTypeInterior", "Combined occlusion indoors", mode);
				for (const auto* key : { "AOAmount", "AOIntensity", "ILAmount" }) {
					number("SSAO_SSIL", key, 1, 0, 10);
					const auto interior = std::string(key) + "Interior";
					const float base = a_editor.draft.Number("SSAO_SSIL", key, a_editor.source.Number("SSAO_SSIL", key, 1));
					number("SSAO_SSIL", interior.c_str(), base, 0, 10);
				}
			}
		}
		if (dmui::ui::CollapsingHeader("Subsurface scattering") && flag("EFFECT", "EnableSubSurfaceScattering")) {
			constexpr auto section = "SUBSURFACESCATTERING";
			flag(section, "IgnoreWeatherSystem", true);
			const bool separate = flag(section, "EnableSeparateInteriorParameters");
			for (const auto& field : kSkinFields) {
				number(section, field.key, field.fallback, field.low, field.high);
				if (separate) {
					const float base = a_editor.draft.Number(section, field.key, a_editor.source.Number(section, field.key, field.fallback));
					const auto key = std::string(field.key) + "Interior";
					number(section, key.c_str(), base, field.low, field.high);
				}
			}
		}
		if (dmui::ui::CollapsingHeader("Water")) {
			if (flag("EFFECT", "EnableWater")) {
				flag("WATER", "EnableDisplacement", true);
				grade("WATER", "DisplacementQuality", "Displacement quality");
				flag("WATER", "EnableSelfReflection", true);
				number("WATER", "ReflectionFlatness", 0, 0, 1);
				if (flag("WATER", "EnableDispersion"))
					number("WATER", "DispersionAmount", 1, 0, 10);
				flag("WATER", "EnableParallax", true);
				number("WATER", "Muddiness", 1, 0, 1);
				if (flag("WATER", "EnableCaustics"))
					number("WATER", "CausticsAmount", 1, 0, 10);
				number("WATER", "ReflectionBlurring", 1, 0, 1);
				const float sunlight = a_editor.draft.Number("WATER", "SunLightingMultiplier", a_editor.source.Number("WATER", "SunLightingMultiplier", 1));
				number("WATER", "SunScatteringMultiplier", sunlight, 0, 1);
				number("WATER", "SunSpecularMultiplier", 1, 0, 1);
				number("WATER", "FresnelMin", 0, 0, 1);
				number("WATER", "FresnelMax", 1, 0, 1);
				number("WATER", "FresnelMultiplier", 1, 0, 4);
				number("WATER", "ReflectionAmount", 1, 0, 1);
			}
		}
		if (dmui::ui::CollapsingHeader("Sky and clouds")) {
			if (flag("EFFECT", "EnableCloudsScattering")) {
				flag("SKYSCATTERING", "EnableCloudsLightingFromMoon", true);
				flag("SKYSCATTERING", "CalculateCloudsEdgeFromScattering");
			}
			if (flag("RAIN", "Enable", true)) {
				flag("RAIN", "PowerArmorHUDRainRefraction");
				flag("RAIN", "EnableSupersampling");
				flag("RAIN", "UseOriginalTexture", true);
			}
			if (flag("EFFECT", "EnableProceduralSun")) {
				number("PROCEDURALSUN", "Size", 1, 0, 12);
				number("PROCEDURALSUN", "EdgeSoftness", 0.4f, 0, 1);
			}
			const bool sky = flag("SKY", "Enable");
			if (sky)
				flag("SKY", "UseProceduralGradientWeights");
			if (sky && flag("SKY", "EnableAnimatedStars")) {
				number("SKY", "StarsAnimationTime", 0.3f, 0, 1);
				number("SKY", "StarsAnimationDensity", 10, 0, 10);
				number("SKY", "StarsAnimationIntensity", 10, 0, 10);
			}
			if (sky && flag("SKYSCATTERING", "EnableCloudsEdge", true)) {
				number("SKY", "CloudsEdgeClamp", 0.5f, 0.05f, 8);
				number("SKY", "CloudsEdgeFadeRange", 1, 0, 1);
			}
		}
		if (dmui::ui::CollapsingHeader("Colour correction")) {
			flag("COLORCORRECTION", "UsePaletteTexture");
			flag("COLORCORRECTION", "UseProceduralCorrection");
			number("COLORCORRECTION", "Brightness", 1, 0, 10000);
			number("COLORCORRECTION", "GammaCurve", 1, 1, 2.2f);
		}
		if (dmui::ui::CollapsingHeader("Adaptation and depth of field")) {
			number("ADAPTATION", "AdaptationSensitivity", 0.5f, 0, 1);
			number("ADAPTATION", "AdaptationTime", 1, 0.05f, 100);
			if (flag("ADAPTATION", "ForceMinMaxValues")) {
				number("ADAPTATION", "AdaptationMin", 0.1f, 0, 65536);
				number("ADAPTATION", "AdaptationMax", 10, 0, 65536);
			}
			number("DEPTHOFFIELD", "FocusingTime", 1, 0.1f, 10);
			number("DEPTHOFFIELD", "ApertureTime", 1, 0.1f, 10);
		}
		if (dmui::ui::CollapsingHeader("Time of day")) {
			number("TIMEOFDAY", "DawnDuration", 2, 0.1f, 6);
			number("TIMEOFDAY", "SunriseTime", 7, 2, 12);
			number("TIMEOFDAY", "DayTime", 13, 0, 24);
			number("TIMEOFDAY", "SunsetTime", 19, 0, 23);
			number("TIMEOFDAY", "DuskDuration", 2, 0.1f, 6);
			number("TIMEOFDAY", "NightTime", 1, 0, 24);
		}
		if (!a_editor.weather.contains(a_weather))
			a_weather.clear();
		if (!a_editor.weather.empty() && dmui::ui::BeginCombo("Edit amounts and shaders for", a_weather.empty() ? "Base" : a_editor.weather.at(a_weather).label.c_str())) {
			if (dmui::ui::Selectable("Base", a_weather.empty()))
				a_weather.clear();
			for (const auto& entry : a_editor.weather)
				if (dmui::ui::Selectable(entry.second.label.c_str(), a_weather == entry.first))
					a_weather = entry.first;
			dmui::ui::EndCombo();
		}
		if (!a_weather.empty()) {
			if (!a_editor.draft.Flag("WEATHER", "EnableMultipleWeathers", a_editor.source.Flag("WEATHER", "EnableMultipleWeathers")))
				dmui::ui::Text("%s", "EnableMultipleWeathers is off. The preset will use base values.");
			if (dmui::ui::Button("Reset this weather to preset values"))
				a_editor.ResetWeather(a_weather);
		}
		Amounts(a_editor, a_weather);
		if (a_editor.host)
			for (auto& stage : a_editor.host->stages)
				DrawStage(stage, a_editor, a_weather);
	}
}
