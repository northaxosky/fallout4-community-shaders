#include "MaterialSettings.h"

#include "SettingManager.h"

#include <cmath>

void E11Materials::Register(SettingManager& a_settings)
{
	a_settings.RegisterBoolSetting("EnableSkyAmbientCalculation", "EFFECT", false, false);
	a_settings.RegisterBoolSetting("EnableReflections", "EFFECT", true, false);
	a_settings.RegisterBoolSetting("EnablePuddleReflections", "EFFECT", true, false);
	a_settings.RegisterTimeOfDaySetting("SkyAmbientTopIntensity", "ENVIRONMENT", 0.0f, 0.0f, 30000.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("SkyAmbientBottomIntensity", "ENVIRONMENT", 0.0f, 0.0f, 30000.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("SpecularAmountMultiplier", "ENVIRONMENT", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("SpecularPowerMultiplier", "ENVIRONMENT", 1.0f, 0.0f, 100.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("Intensity", "GAMELENSFLARE", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	a_settings.RegisterFloatSetting("Quality", "REFLECTIONS", -1.0f, -1.0f, 3.0f, 1.0f, false);

	a_settings.SetSettingLegacyKey("SunLightingMultiplier", "WATER", "SunScatteringMultiplier");
	a_settings.RegisterBoolSetting("EnableDisplacement", "WATER", true, false);
	a_settings.RegisterBoolSetting("EnableDispersion", "WATER", false, false);
	a_settings.RegisterBoolSetting("EnableParallax", "WATER", true, false);
	a_settings.RegisterBoolSetting("EnableSelfReflection", "WATER", true, false);
	a_settings.RegisterFloatSetting("ReflectionBlurring", "WATER", 1.0f, 0.0f, 1.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("ReflectionFlatness", "WATER", 0.0f, 0.0f, 1.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("DisplacementQuality", "WATER", -1.0f, -1.0f, 3.0f, 1.0f, false);
	a_settings.RegisterFloatSetting("DispersionAmount", "WATER", 1.0f, 0.0f, 10.0f, 0.01f, false);
	a_settings.RegisterFloatSetting("CausticsAmount", "WATER", 1.0f, 0.0f, 10.0f, 0.01f, false);

	a_settings.RegisterBoolSetting("PowerArmorHUDRainRefraction", "RAIN", false, false);
	a_settings.RegisterBoolSetting("EnableSupersampling", "RAIN", false, false);
	a_settings.RegisterBoolSetting("UseOriginalTexture", "RAIN", true, false);
	a_settings.RegisterTimeOfDaySetting("MotionBluriness", "RAIN", 0.0f, 0.0f, 1.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("RefractionFactor", "RAIN", 0.0f, 0.0f, 1.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("Brightness", "RAIN", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	a_settings.RegisterTimeOfDaySetting("WaterSplashAmount", "RAIN", 0.0f, 0.0f, 10.0f, 0.01f, true);
	a_settings.RegisterColorTimeOfDaySetting("ColorFilter", "RAIN", { 1.0f, 1.0f, 1.0f }, true);

	a_settings.SetSettingDependency("SkyAmbientTopIntensity", "ENVIRONMENT", "EnableSkyAmbientCalculation", "EFFECT");
	a_settings.SetSettingDependency("SkyAmbientBottomIntensity", "ENVIRONMENT", "EnableSkyAmbientCalculation", "EFFECT");
	a_settings.SetCategoryDependency("REFLECTIONS", "EnableReflections", "EFFECT");
	a_settings.SetSettingDependency("DisplacementQuality", "WATER", "EnableDisplacement", "WATER");
	a_settings.SetSettingDependency("DispersionAmount", "WATER", "EnableDispersion", "WATER");
	a_settings.SetSettingDependency("CausticsAmount", "WATER", "EnableCaustics", "WATER");
}

E11Materials::Settings E11Materials::Resolve(SettingManager& a_settings, bool a_interior)
{
	const auto quality = [&](std::string_view a_key, std::string_view a_category) {
		const float value = a_settings.GetValue<float>(a_key, a_category);
		return value >= 0 && value <= 2 && std::floor(value) == value ? static_cast<int>(value) : -1;
	};

	Settings result;
	if (!a_interior && a_settings.GetValue<bool>("EnableSkyAmbientCalculation", "EFFECT")) {
		result.skyTop = a_settings.GetInterpolatedTimeOfDayValue("SkyAmbientTopIntensity", "ENVIRONMENT");
		result.skyBottom = a_settings.GetInterpolatedTimeOfDayValue("SkyAmbientBottomIntensity", "ENVIRONMENT");
	}
	result.specular = a_settings.GetInterpolatedTimeOfDayValue("SpecularAmountMultiplier", "ENVIRONMENT");
	result.power = a_settings.GetInterpolatedTimeOfDayValue("SpecularPowerMultiplier", "ENVIRONMENT");
	result.flare = a_settings.GetInterpolatedTimeOfDayValue("Intensity", "GAMELENSFLARE");
	const int filter = quality("Quality", "REFLECTIONS");
	result.reflections = !a_settings.GetValue<bool>("EnableReflections", "EFFECT") ? 0 : filter < 0 ? -1 :
	                                                                                                  3 - filter;
	result.puddles = a_settings.GetValue<bool>("EnablePuddleReflections", "EFFECT");

	if (a_settings.GetValue<bool>("EnableWater", "EFFECT")) {
		result.water = { a_settings.GetInterpolatedTimeOfDayValue("Brightness", "WATER"), a_settings.GetValue<float>("ReflectionBlurring", "WATER"),
			a_settings.GetValue<bool>("EnableDisplacement", "WATER") ? 1.0f : 0.0f, a_settings.GetValue<bool>("EnableParallax", "WATER") ? 1.0f : 0.0f };
		result.flatness = a_settings.GetValue<float>("ReflectionFlatness", "WATER");
		result.selfReflection = a_settings.GetValue<bool>("EnableSelfReflection", "WATER");
		result.displacement = quality("DisplacementQuality", "WATER");
		if (a_settings.GetValue<bool>("EnableDispersion", "WATER"))
			result.dispersion = a_settings.GetValue<float>("DispersionAmount", "WATER");
		if (a_settings.HasBaseValue("EnableCaustics", "WATER"))
			result.caustics = a_settings.GetValue<bool>("EnableCaustics", "WATER") ? a_settings.GetValue<float>("CausticsAmount", "WATER") : 0.0f;
	}

	result.drops = !a_interior && a_settings.GetValue<bool>("Enable", "RAIN");
	if (result.drops) {
		result.visor = a_settings.GetValue<bool>("PowerArmorHUDRainRefraction", "RAIN");
		result.supersample = a_settings.GetValue<bool>("EnableSupersampling", "RAIN");
		result.originalTexture = a_settings.GetValue<bool>("UseOriginalTexture", "RAIN");
		result.stretch = a_settings.GetInterpolatedTimeOfDayValue("MotionStretch", "RAIN");
		result.transparency = a_settings.GetInterpolatedTimeOfDayValue("MotionTransparency", "RAIN");
		result.blur = a_settings.GetInterpolatedTimeOfDayValue("MotionBluriness", "RAIN");
		result.refraction = a_settings.GetInterpolatedTimeOfDayValue("RefractionFactor", "RAIN");
		result.splash = a_settings.GetInterpolatedTimeOfDayValue("WaterSplashAmount", "RAIN");
		const float brightness = a_settings.GetInterpolatedTimeOfDayValue("Brightness", "RAIN");
		const auto tint = a_settings.GetInterpolatedColorTimeOfDayValue("ColorFilter", "RAIN");
		result.tint = { tint.x * brightness, tint.y * brightness, tint.z * brightness };
	}
	return result;
}
