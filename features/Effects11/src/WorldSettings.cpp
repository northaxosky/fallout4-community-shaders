#include "WorldSettings.h"

#include "EffectManager.h"
#include "SettingManager.h"

#include "RE/S/Sky.h"
#include "RE/T/TESWeather.h"
#include "World/Sky.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace
{
	const auto neutral = std::make_shared<const WorldSettings>();
	std::atomic<std::shared_ptr<const WorldSettings>> published{ neutral };

	using PerFrame = cs::render::ENBSettings;

	/** @brief Sun direction used for sky scattering; mirrored below the horizon while the sun disc is hidden. */
	float3 scatteringSunDirection = { 0.0f, 0.0f, 1.0f };

	// FO4: the shared block holds colors and directions as arrays.
	void Store(float (&a_out)[3], const float3& a_value)
	{
		a_out[0] = a_value.x;
		a_out[1] = a_value.y;
		a_out[2] = a_value.z;
	}

	void UpdateSkyScattering(PerFrame& a_data)
	{
		auto& settingManager = SettingManager::GetSingleton();
		auto timeOfDay = [&](const char* a_key, const char* a_category = "SKYSCATTERING") {
			return settingManager.GetInterpolatedTimeOfDayValue(a_key, a_category);
		};

		// Mirror the direction below the horizon while the sun is hidden (e.g. by a weather)
		if (float3 direction; cs::engine::TryGetSunDiscDirectionWS(direction.x, direction.y, direction.z)) {
			if (cs::engine::SunDiscVisibility() <= 0.0f && direction.z > 0.0f)
				direction.z = -direction.z;
			scatteringSunDirection = direction;
		}

		// FO4: SkyScatteringColor and the dust tint made from it stay zero until the sun color grade they are tinted with is ported.
		const float sunHeight = scatteringSunDirection.z;
		const float dustVolume = timeOfDay("DustVolume");
		const float horizonRange = timeOfDay("HorizonRange");
		const float atmosphereThickness = timeOfDay("AtmosphereThickness");
		const float airGlowRange = timeOfDay("AirGlowRange");
		const float sunGlowRange = timeOfDay("SunGlowRange");
		const float moonGlowRange = timeOfDay("MoonGlowRange");
		const float amount = timeOfDay("Amount");

		a_data.SkyScatteringIntensity = timeOfDay("Intensity");
		a_data.SkyScatteringShadowAmount = std::clamp(timeOfDay("ShadowAmount"), 0.0f, 1.0f);
		a_data.SkyScatteringAmount = amount * amount;
		a_data.SkyScatteringDustDarkening = timeOfDay("DustDarkening");
		a_data.SkyScatteringDustVolume = 0.02f / std::max(dustVolume * dustVolume, 1e-7f);
		Store(a_data.SkyScatteringSunDirection, scatteringSunDirection);
		a_data.SkyScatteringSunVisibility = std::clamp((sunHeight + 0.1f) * 5.0f, 0.0f, 1.0f);
		a_data.SkyScatteringHorizonRange = 1.0f / std::max(horizonRange * horizonRange * horizonRange, 1e-6f);
		a_data.SkyScatteringAtmosphereThickness = 100.0f / std::max(atmosphereThickness * atmosphereThickness, 1e-6f);
		a_data.SkyScatteringAirGlowIntensity = timeOfDay("AirGlowIntensity");
		a_data.SkyScatteringAirGlowRange = 1.0f / std::max(airGlowRange * airGlowRange, 1e-6f);
		a_data.SkyScatteringSunGlowIntensity = timeOfDay("SunGlowIntensity");
		a_data.SkyScatteringSunGlowRange = 10.0f / std::max(sunGlowRange * sunGlowRange, 1e-6f);
		a_data.SkyScatteringMoonGlowAmount = timeOfDay("MoonGlowAmount");
		a_data.SkyScatteringMoonGlowRange = 10.0f / std::max(moonGlowRange * moonGlowRange, 1e-6f);
		a_data.SkyScatteringSunIntensity = timeOfDay("SunIntensity", "SKY");

		const float cloudsIntensity = timeOfDay("CloudsIntensity", "SKY");
		a_data.CloudsIntensity = cloudsIntensity;
		Store(a_data.CloudsColorFilter, settingManager.GetInterpolatedColorTimeOfDayValue("CloudsColorFilter", "SKY"));
		a_data.CloudsVertexAlphaBoost = timeOfDay("CloudsVertexAlphaBoost", "SKY");
		a_data.CloudsEdgeClamp = settingManager.GetValue<float>("CloudsEdgeClamp", "SKY");
		a_data.CloudsEdgeFadePower = 64.0f - 60.0f * settingManager.GetValue<float>("CloudsEdgeFadeRange", "SKY");

		a_data.CloudsLightingSunIntensity = cloudsIntensity * timeOfDay("CloudsLightingSunMultiplier") + timeOfDay("CloudsLightingSunMinIntensity");
		a_data.CloudsLightingMoonIntensity = timeOfDay("CloudsLightingMoonIntensity");
		a_data.EnableCloudsLightingFromMoon = settingManager.GetValue<bool>("EnableCloudsLightingFromMoon", "SKYSCATTERING");
		a_data.CalculateCloudsEdgeFromScattering = settingManager.GetValue<bool>("CalculateCloudsEdgeFromScattering", "SKYSCATTERING");
		a_data.CloudsLightingDesaturation = std::clamp(timeOfDay("CloudsLightingDesaturation"), -1.0f, 1.0f);
		a_data.CloudsLightingForwardScattering = std::max(0.0f, timeOfDay("CloudsLightingForwardScattering"));
		a_data.CloudsLightingDensity = std::max(0.0f, timeOfDay("CloudsLightingDensity"));
		// FO4: the billboard sizes stay zero; how the game keeps the bounds of the sun and moon quads is not known.
	}

	PerFrame GetCommonBufferData(bool a_enableEffect, float a_radianceLimit)
	{
		auto& settingManager = SettingManager::GetSingleton();
		PerFrame data{};

		data.Enable = a_enableEffect;
		data.ColorPow = settingManager.GetInterpolatedTimeOfDayValue("ColorPow", "ENVIRONMENT");
		if (a_enableEffect)
			data.SkyScaleMultiplier = settingManager.GetValue<bool>("DisableWrongSkyMath", "SKY") ? 0.0f : settingManager.GetInterpolatedTimeOfDayValue("GradientIntensity", "SKY");

		data.CloudsCurve = settingManager.GetInterpolatedTimeOfDayValue("CloudsCurve", "SKY");
		data.CloudsDesaturation = settingManager.GetInterpolatedTimeOfDayValue("CloudsDesaturation", "SKY");
		data.CloudsEdgeIntensity = settingManager.GetValue<bool>("EnableCloudsEdge", "SKYSCATTERING") ? settingManager.GetValue<float>("CloudsEdgeIntensity", "SKY") : 0.0f;
		data.CloudsEdgeMoonMultiplier = settingManager.GetInterpolatedTimeOfDayValue("CloudsEdgeMoonMultiplier", "SKY");

		// StarsCurve 1..4 maps to a 0..1 blend from linear stars toward stars^4
		data.StarsCurve = std::max((settingManager.GetInterpolatedTimeOfDayValue("StarsCurve", "SKY") - 1.0f) / 3.0f, 0.0f);
		data.StarsIntensity = settingManager.GetInterpolatedTimeOfDayValue("StarsIntensity", "SKY");
		data.MoonCurve = settingManager.GetInterpolatedTimeOfDayValue("MoonCurve", "SKY");
		data.EnableAnimatedStars = settingManager.GetValue<bool>("EnableAnimatedStars", "SKY");
		data.StarsAnimationTime = settingManager.GetValue<float>("StarsAnimationTime", "SKY");
		data.StarsAnimationDensity = settingManager.GetValue<float>("StarsAnimationDensity", "SKY");
		data.StarsAnimationIntensity = settingManager.GetValue<float>("StarsAnimationIntensity", "SKY");
		data.AuroraIntensity = settingManager.GetInterpolatedTimeOfDayValue("AuroraBorealisIntensity", "SKY");
		data.AuroraCurve = settingManager.GetInterpolatedTimeOfDayValue("AuroraBorealisCurve", "SKY");
		data.FixBlackCrush = settingManager.GetValue<bool>("FixBlackCrush", "SKY");

		data.VolumetricRaysDesaturation = settingManager.GetInterpolatedTimeOfDayValue("Desaturation", "GAMEVOLUMETRICRAYS");
		Store(data.VolumetricRaysColorFilter, settingManager.GetInterpolatedColorTimeOfDayValue("ColorFilter", "GAMEVOLUMETRICRAYS"));

		data.UseProceduralGradientWeights = a_enableEffect && settingManager.GetValue<bool>("UseProceduralGradientWeights", "SKY");
		data.ProceduralGradientWeightCurve = settingManager.GetInterpolatedTimeOfDayValue("ProceduralGradientWeightCurve", "SKY");

		data.LightSpriteIntensity = settingManager.GetInterpolatedTimeOfDayValue("Intensity", "LIGHTSPRITE");
		data.LightSpriteCurve = settingManager.GetInterpolatedTimeOfDayValue("Curve", "LIGHTSPRITE");

		Store(data.VolumetricFogColorFilter, settingManager.GetInterpolatedColorTimeOfDayValue("ColorFilter", "VOLUMETRICFOG"));
		data.VolumetricFogIntensity = settingManager.GetInterpolatedTimeOfDayValue("Intensity", "VOLUMETRICFOG");
		data.VolumetricFogCurve = settingManager.GetInterpolatedTimeOfDayValue("Curve", "VOLUMETRICFOG");
		data.VolumetricFogOpacity = settingManager.GetInterpolatedTimeOfDayValue("Opacity", "VOLUMETRICFOG");
		data.VolumetricFogShadowAmount = settingManager.GetInterpolatedTimeOfDayValue("ShadowAmount", "VOLUMETRICFOG");
		data.VolumetricFogEnableLighting = settingManager.GetValue<bool>("EnableLighting", "VOLUMETRICFOG");
		data.VolumetricFogEnableShadows = settingManager.GetValue<bool>("EnableShadows", "VOLUMETRICFOG");

		// FO4: the game has godrays instead of volumetric lighting, so its light scale and custom color stay zero.
		data.GameVolumetricRaysDisableDithering = settingManager.GetValue<bool>("DisableGameDithering", "GAMEVOLUMETRICRAYS");

		data.ParticleIntensity = settingManager.GetInterpolatedTimeOfDayValue("Intensity", "PARTICLE");
		data.ParticleLightingInfluence = settingManager.GetInterpolatedTimeOfDayValue("LightingInfluence", "PARTICLE");
		data.ParticleAmbientInfluence = settingManager.GetInterpolatedTimeOfDayValue("AmbientInfluence", "PARTICLE");
		data.ParticlePointLightingInfluence = settingManager.GetInterpolatedTimeOfDayValue("PointLightingInfluence", "PARTICLE");

		data.EnableVolumetricRays = a_enableEffect && settingManager.GetValue<bool>("EnableVolumetricRays", "EFFECT");
		data.VolumetricRaysIntensity = settingManager.GetInterpolatedTimeOfDayValue("Intensity", "VOLUMETRICRAYS");
		data.VolumetricRaysDensity = settingManager.GetInterpolatedTimeOfDayValue("Density", "VOLUMETRICRAYS");
		data.VolumetricRaysSkyColorAmount = settingManager.GetInterpolatedTimeOfDayValue("SkyColorAmount", "VOLUMETRICRAYS");
		// Indexed by [VOLUMETRICRAYS] Quality + 1; lower Quality values are finer.
		static constexpr uint32_t volumetricRaysSamples[4] = { 24, 16, 12, 8 };
		data.VolumetricRaysSampleCount = volumetricRaysSamples[std::clamp(static_cast<int>(std::lround(settingManager.GetValue<float>("Quality", "VOLUMETRICRAYS"))) + 1, 0, 3)];
		if (const auto* sky = RE::Sky::GetSingleton()) {
			const auto& horizonColor = sky->skyColor[RE::TESWeather::kHorizon];
			Store(data.VolumetricRaysSkyColor, { horizonColor.r, horizonColor.g, horizonColor.b });
		}

		data.EnableCloudsScattering = a_enableEffect && settingManager.GetValue<bool>("EnableCloudsScattering", "EFFECT");
		UpdateSkyScattering(data);

		data.FireIntensity = settingManager.GetInterpolatedTimeOfDayValue("Intensity", "FIRE");
		data.FireCurve = settingManager.GetInterpolatedTimeOfDayValue("Curve", "FIRE");

		data.EnableProceduralSun = a_enableEffect && settingManager.GetValue<bool>("EnableProceduralSun", "EFFECT");

		data.EnableWater = a_enableEffect && settingManager.GetValue<bool>("EnableWater", "EFFECT");
		data.WaterWavesAmplitude = settingManager.GetInterpolatedTimeOfDayValue("WavesAmplitude", "WATER");
		data.WaterMuddiness = settingManager.GetValue<float>("Muddiness", "WATER");
		data.WaterSunLightingMultiplier = settingManager.GetValue<float>("SunLightingMultiplier", "WATER");
		data.WaterSunSpecularMultiplier = settingManager.GetValue<float>("SunSpecularMultiplier", "WATER");
		data.WaterFresnelMin = settingManager.GetValue<float>("FresnelMin", "WATER");
		data.WaterFresnelMax = settingManager.GetValue<float>("FresnelMax", "WATER");
		data.WaterFresnelMultiplier = settingManager.GetValue<float>("FresnelMultiplier", "WATER");
		data.WaterReflectionAmount = settingManager.GetValue<float>("ReflectionAmount", "WATER");

		{
			// Keeps the halo falloff finite: an infinite one makes the halo inf * 0 = NaN at the disc edge
			static constexpr float minHaloFalloffFactor = 1e-3f;
			const float size = std::max(settingManager.GetValue<float>("Size", "PROCEDURALSUN"), 0.0f);
			const float edgeSoftness = settingManager.GetValue<float>("EdgeSoftness", "PROCEDURALSUN");
			const float glowCurve = std::max(minHaloFalloffFactor, settingManager.GetInterpolatedTimeOfDayValue("GlowCurve", "PROCEDURALSUN"));

			// FO4: the disc and halo cosines and the disc radiance stay zero with the sun's billboard size.
			const float diskRadius = std::min(size * 0.04f, 1.0f);
			// The old edge spanned softness^2 of the disc's squared radius, and the disc profile works in the same space
			data.ProceduralSunEdgeSoftness = std::clamp(edgeSoftness * edgeSoftness, 0.01f, 1.0f);
			data.ProceduralSunHaloFalloff = 100.0f / (std::max(1.0f - diskRadius * diskRadius, minHaloFalloffFactor) * glowCurve);
			data.ProceduralSunHaloIntensity = std::max(settingManager.GetInterpolatedTimeOfDayValue("GlowIntensity", "PROCEDURALSUN"), 0.0f);
			data.ProceduralSunRadianceLimit = a_radianceLimit;
		}

		return data;
	}
}

std::shared_ptr<const WorldSettings> WorldSettings::Get()
{
	return published.load(std::memory_order_acquire);
}

void WorldSettings::Publish(uint32_t a_frame, bool a_enableEffect, float a_radianceLimit)
{
	auto& settingManager = SettingManager::GetSingleton();
	const auto& effectManager = EffectManager::GetSingleton();
	const auto& commonData = effectManager.GetCommonData();

	auto settings = std::make_shared<WorldSettings>();
	settings->frame = a_frame;
	settings->enableEffect = a_enableEffect;
	std::ranges::copy(commonData.timeOfDay1, settings->timeOfDay1);
	std::ranges::copy(commonData.timeOfDay2, settings->timeOfDay2);
	settings->currentWeatherID = effectManager.currentWeatherID;
	settings->previousWeatherID = effectManager.previousWeatherID;
	settings->weatherBlend = commonData.weather[2];

	settings->pointLighting.curve = settingManager.GetInterpolatedTimeOfDayValue("PointLightingCurve", "ENVIRONMENT");
	settings->pointLighting.desaturation = settingManager.GetInterpolatedTimeOfDayValue("PointLightingDesaturation", "ENVIRONMENT");
	settings->pointLighting.intensity = settingManager.GetInterpolatedTimeOfDayValue("PointLightingIntensity", "ENVIRONMENT");

	settings->perFrame = GetCommonBufferData(a_enableEffect, a_radianceLimit);

	published.store(std::move(settings), std::memory_order_release);
}

void WorldSettings::Clear()
{
	published.store(neutral, std::memory_order_release);
}
