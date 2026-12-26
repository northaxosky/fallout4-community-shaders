#include "LightingSettings.h"

#include "SettingManager.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace
{
	struct SkinField
	{
		const char* key;
		const char* interior;
		float cs::render::SkinLayers::* member;
		float initial;
		float low;
		float high;
	};

	constexpr SkinField kSkinFields[]{
		{ "Radius", "RadiusInterior", &cs::render::SkinLayers::radius, 1, 0, 100 },
		{ "Amount", "AmountInterior", &cs::render::SkinLayers::amount, 1, 0, 1 },
		{ "SubdermalTranslucency", "SubdermalTranslucencyInterior", &cs::render::SkinLayers::translucency, 0, 0, 1 },
		{ "SubdermalPhase", "SubdermalPhaseInterior", &cs::render::SkinLayers::phase, 0, -0.999f, 0.999f },
		{ "EpidermalAmount", "EpidermalAmountInterior", &cs::render::SkinLayers::outer, 1, 0, 100 },
		{ "SubdermalAmount", "SubdermalAmountInterior", &cs::render::SkinLayers::inner, 1, 0, 100 },
		{ "EpidermalDiffuseSaturation", "EpidermalDiffuseSaturationInterior", &cs::render::SkinLayers::outerSaturation, 0, -1, 1 },
		{ "SubdermalDiffuseSaturation", "SubdermalDiffuseSaturationInterior", &cs::render::SkinLayers::innerSaturation, 0, -1, 1 },
		{ "EpidermalMix", "EpidermalMixInterior", &cs::render::SkinLayers::outerMix, 1, 0, 1 },
		{ "SubdermalMix", "SubdermalMixInterior", &cs::render::SkinLayers::innerMix, 1, 0, 1 }
	};

	int Quality(float a_value)
	{
		return a_value >= 0 && a_value <= 2 && std::floor(a_value) == a_value ? static_cast<int>(a_value) : -1;
	}

	int Resolution(float a_scale)
	{
		if (a_scale == 1.0f)
			return 0;
		if (a_scale == 0.5f)
			return 1;
		return a_scale == 0.25f ? 2 : -1;
	}
}

// FO4: these controls supplement the shared preset registry. Missing switches leave each CS feature in control.
void E11Lighting::Register(SettingManager& a_settings)
{
	a_settings.RegisterBoolSetting("UseOriginalObjectsProcessing", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableDetailedShadow", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableComplexParallax", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableSkylighting", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableSubSurfaceScattering", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableSSAO", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableCaustics", "WATER", false, false);

	// Reserve the values outside 0 to 2 for presets requesting the configured CS quality.
	a_settings.RegisterFloatSetting("DetailedShadowQuality", "SHADOW", -1.0f, -1.0f, 3.0f, 1.0f, false);
	a_settings.RegisterBoolSetting("DetailedShadowFirstPersonModels", "SHADOW", false, false);
	a_settings.RegisterFloatSetting("Quality", "COMPLEXPARALLAX", -1.0f, -1.0f, 3.0f, 1.0f, false);
	a_settings.RegisterTimeOfDaySetting("AmbientMinLevel", "SKYLIGHTING", 0.0f, 0.0f, 1.0f, 0.01f, true);
	a_settings.RegisterBoolSetting("ForceOpacity", "CLOUDSHADOWS", false, false);
	a_settings.RegisterBoolSetting("EnableAtNight", "CLOUDSHADOWS", true, false);
	a_settings.RegisterTimeOfDaySetting("Opacity", "CLOUDSHADOWS", 0.5f, 0.0f, 4.0f, 0.01f, true);

	a_settings.RegisterBoolSetting("EnableExterior", "SSAO_SSIL", true, false);
	a_settings.RegisterBoolSetting("EnableInterior", "SSAO_SSIL", true, false);
	a_settings.RegisterBoolSetting("UseSelfIntersecting", "SSAO_SSIL", true, false);
	a_settings.RegisterBoolSetting("UseIndirectLighting", "SSAO_SSIL", false, false);
	a_settings.RegisterBoolSetting("UseComplexAmbientOcclusion", "SSAO_SSIL", true, false);
	a_settings.RegisterBoolSetting("EnableComplexFilter", "SSAO_SSIL", false, false);
	a_settings.RegisterFloatSetting("SamplingQuality", "SSAO_SSIL", -1.0f, -1.0f, 3.0f, 1.0f, false);
	a_settings.RegisterFloatSetting("FilterBluriness", "SSAO_SSIL", -1.0f, -1.0f, 3.0f, 1.0f, false);
	a_settings.RegisterFloatSetting("ResolutionScale", "SSAO_SSIL", 0.0f, 0.0f, 2.0f, 0.25f, false);
	a_settings.RegisterFloatSetting("SourceTexturesScale", "SSAO_SSIL", 0.0f, 0.0f, 2.0f, 0.25f, false);
	a_settings.RegisterFloatSetting("SamplingRange", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("AOIntensity", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("AOIntensityInterior", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("AOAmount", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("AOAmountInterior", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("ILAmount", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("ILAmountInterior", "SSAO_SSIL", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("AOMixingType", "SSAO_SSIL", 0.0f, 0.0f, 3.0f, 1.0f, false);
	a_settings.RegisterFloatSetting("AOMixingTypeInterior", "SSAO_SSIL", 0.0f, 0.0f, 3.0f, 1.0f, false);

	a_settings.RegisterBoolSetting("EnableSeparateInteriorParameters", "SUBSURFACESCATTERING", false, false);
	for (const auto& field : kSkinFields) {
		a_settings.RegisterFloatSetting(field.key, "SUBSURFACESCATTERING", field.initial, field.low, field.high, 0.01f, true);
		a_settings.RegisterFloatSetting(field.interior, "SUBSURFACESCATTERING", field.initial, field.low, field.high, 0.01f, true);
		a_settings.SetSettingDependency(field.interior, "SUBSURFACESCATTERING", "EnableSeparateInteriorParameters", "SUBSURFACESCATTERING");
	}

	a_settings.SetCategoryDependency("SSAO_SSIL", "EnableSSAO", "EFFECT");
	a_settings.SetCategoryDependency("SHADOW", "EnableDetailedShadow", "EFFECT");
	a_settings.SetCategoryDependency("SKYLIGHTING", "EnableSkylighting", "EFFECT");
	a_settings.SetCategoryDependency("COMPLEXPARALLAX", "EnableComplexParallax", "EFFECT");
	a_settings.SetCategoryDependency("SUBSURFACESCATTERING", "EnableSubSurfaceScattering", "EFFECT");
	a_settings.SetSettingDependency("Opacity", "CLOUDSHADOWS", "ForceOpacity", "CLOUDSHADOWS");
	a_settings.SetSettingDependency("ILAmount", "SSAO_SSIL", "UseIndirectLighting", "SSAO_SSIL");
	a_settings.SetSettingDependency("ILAmountInterior", "SSAO_SSIL", "UseIndirectLighting", "SSAO_SSIL");
}

cs::render::PresetLighting E11Lighting::Resolve(SettingManager& a_settings, bool a_interior)
{
	cs::render::PresetLighting pass{};
	if (a_settings.GetValue<bool>("UseOriginalObjectsProcessing", "EFFECT"))
		return pass;

	const auto optionalFlag = [&](std::string_view key, std::string_view category = "EFFECT") -> std::optional<bool> {
		if (!a_settings.HasBaseValue(key, category))
			return std::nullopt;
		return a_settings.GetValue<bool>(key, category);
	};

	pass.shadows = optionalFlag("EnableDetailedShadow");
	pass.firstPersonShadows = a_settings.GetValue<bool>("DetailedShadowFirstPersonModels", "SHADOW");
	pass.shadowQuality = Quality(a_settings.GetValue<float>("DetailedShadowQuality", "SHADOW"));
	pass.complexParallax = optionalFlag("EnableComplexParallax");
	if (pass.complexParallax.value_or(false))
		pass.extendedMaterials = true;
	pass.parallaxQuality = Quality(a_settings.GetValue<float>("Quality", "COMPLEXPARALLAX"));
	if (a_settings.GetValue<bool>("EnableWater", "EFFECT") && a_settings.GetValue<bool>("EnableCaustics", "WATER"))
		pass.waterEffects = true;

	pass.skylighting = optionalFlag("EnableSkylighting");
	pass.minimum = a_settings.GetInterpolatedTimeOfDayValue("AmbientMinLevel", "SKYLIGHTING");
	pass.imageBased = optionalFlag("EnableImageBasedLighting");
	if (a_interior && pass.imageBased)
		pass.imageBased = false;
	if (pass.imageBased.value_or(false))
		pass.skyScale = a_settings.GetInterpolatedTimeOfDayValue("MultiplicativeAmount", "IMAGEBASEDLIGHTING");

	pass.cloudShadows = optionalFlag("EnableCloudShadows");
	if (!a_interior && pass.cloudShadows.value_or(false)) {
		const bool forced = a_settings.GetValue<bool>("ForceOpacity", "CLOUDSHADOWS");
		float opacity = a_settings.GetInterpolatedTimeOfDayValue(forced ? "Opacity" : "Amount", "CLOUDSHADOWS");
		if (!a_settings.GetValue<bool>("EnableAtNight", "CLOUDSHADOWS"))
			opacity *= std::clamp(1.0f - a_settings.GetNightWeight(), 0.0f, 1.0f);
		pass.cloudOpacity = opacity;
	}

	pass.skin = optionalFlag("EnableSubSurfaceScattering");
	if (pass.skin.value_or(false)) {
		const bool separate = a_interior && a_settings.GetValue<bool>("EnableSeparateInteriorParameters", "SUBSURFACESCATTERING");
		for (const auto& field : kSkinFields)
			pass.layers.*field.member = a_settings.GetSceneFloat(field.key, "SUBSURFACESCATTERING", separate ? field.interior : "");
	}

	pass.occlusion = optionalFlag("EnableSSAO");
	if (!pass.occlusion)
		return pass;

	pass.occlusion = *pass.occlusion && a_settings.GetValue<bool>(a_interior ? "EnableInterior" : "EnableExterior", "SSAO_SSIL");
	const auto value = [&](std::string_view key, std::string_view interior) {
		return a_settings.GetSceneFloat(key, "SSAO_SSIL", a_interior ? interior : "");
	};
	pass.intensity = value("AOIntensity", "AOIntensityInterior");
	pass.amount = value("AOAmount", "AOAmountInterior");
	pass.combined = value("AOMixingType", "AOMixingTypeInterior") == 2.0f;
	if (a_settings.GetValue<bool>("UseIndirectLighting", "SSAO_SSIL"))
		pass.indirect = value("ILAmount", "ILAmountInterior");
	pass.selfIntersecting = a_settings.GetValue<bool>("UseSelfIntersecting", "SSAO_SSIL");
	pass.complexOcclusion = optionalFlag("UseComplexAmbientOcclusion", "SSAO_SSIL");
	pass.complexFilter = optionalFlag("EnableComplexFilter", "SSAO_SSIL");
	pass.blur = Quality(a_settings.GetValue<float>("FilterBluriness", "SSAO_SSIL"));
	pass.samplingQuality = Quality(a_settings.GetValue<float>("SamplingQuality", "SSAO_SSIL"));
	pass.samplingRange = a_settings.GetValue<float>("SamplingRange", "SSAO_SSIL");
	pass.sourceMip = Resolution(a_settings.GetValue<float>("SourceTexturesScale", "SSAO_SSIL"));
	const float scale = a_settings.GetValue<float>("ResolutionScale", "SSAO_SSIL");
	pass.resolution = scale == 0.75f ? cs::render::PresetLighting::kThreeQuarter : Resolution(scale);
	return pass;
}
