#include "WorldSettings.h"

#include "EffectManager.h"
#include "LightingSettings.h"
#include "SettingManager.h"

#include "RE/B/BSTriShape.h"
#include "RE/M/Moon.h"
#include "RE/N/NVGodrays.h"
#include "RE/S/Sky.h"
#include "RE/S/Sun.h"
#include "RE/T/TESWeather.h"
#include "World/Sky.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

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

	float BillboardHalfTan(const RE::BSTriShape* a_mesh, const RE::NiPoint3& a_viewer)
	{
		if (!a_mesh)
			return 0.0f;
		const auto& bound = a_mesh->worldBound;
		const float distance = std::sqrt((bound.center - a_viewer).SqrLength());
		if (!std::isfinite(distance) || distance <= 0.0f || !std::isfinite(bound.fRadius) || bound.fRadius <= 0.0f)
			return 0.0f;
		return bound.fRadius * std::numbers::sqrt2_v<float> * 0.5f / distance;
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

		const float sunHeight = scatteringSunDirection.z;
		const float sunFade = std::sqrt(std::clamp(1.0f + 2.0f * sunHeight, 0.0f, 1.0f));
		float3 tint{ 1.0f, 1.0f, 1.0f };
		if (const auto* sky = RE::Sky::GetSingleton()) {
			// FO4: the sky colour update has already applied SunIntensity to the disc.
			const auto& disc = sky->skyColor[RE::TESWeather::kSun];
			const float peak = std::max({ disc.r, disc.g, disc.b, timeOfDay("SunIntensity", "SKY"), 1e-6f });
			tint = float3{ std::max(disc.r, 0.0f), std::max(disc.g, 0.0f), std::max(disc.b, 0.0f) } / peak;
			if (sky->root) {
				const auto& viewer = sky->root->world.translate;
				a_data.SunBillboardTan = BillboardHalfTan(sky->sun ? sky->sun->sunBase.get() : nullptr, viewer);
				a_data.MasserBillboardTan = BillboardHalfTan(sky->masser ? sky->masser->moonMesh.get() : nullptr, viewer);
				a_data.SecundaBillboardTan = BillboardHalfTan(sky->secunda ? sky->secunda->moonMesh.get() : nullptr, viewer);
			}
		}
		const float3 color = float3::Lerp(float3{ 1, 1, 1 }, tint, timeOfDay("ColorFromSun")) *
		                     settingManager.GetInterpolatedColorTimeOfDayValue("ScatteringColor", "SKYSCATTERING") * sunFade;
		Store(a_data.SkyScatteringColor, color);
		const float peak = std::max({ color.x, color.y, color.z, 1e-6f });
		const float dust = timeOfDay("DustDensity");
		const float density = 2.0f * dust * dust;
		Store(a_data.SkyScatteringDustTint, { std::max(0.0f, 1.0f - color.x / peak) * density,
												std::max(0.0f, 1.0f - color.y / peak) * density, std::max(0.0f, 1.0f - color.z / peak) * density });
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
	}

	PerFrame GetCommonBufferData(bool a_enableEffect, bool a_volume, float a_radianceLimit)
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

		data.EnableVolumetricRays = a_volume;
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

			const float diskRadius = std::min(size * 0.04f, 1.0f);
			// FO4: without a valid disc mesh the shader must keep the game sun.
			if (data.SunBillboardTan > 0.0f) {
				const float angle = std::atan(diskRadius * data.SunBillboardTan);
				data.ProceduralSunDiskCos = std::cos(angle);
				data.ProceduralSunHaloCos = 1.0f / std::sqrt(1.0f + data.SunBillboardTan * data.SunBillboardTan);
				const float reference = std::sin(DirectX::XMConvertToRadians(0.5f));
				const float halfSin = std::sin(0.5f * angle);
				data.ProceduralSunDiskRadiance = halfSin > 0.0f ? (reference * reference) / (halfSin * halfSin) : 0.0f;
			}
			// The old edge spanned softness^2 of the disc's squared radius, and the disc profile works in the same space
			data.ProceduralSunEdgeSoftness = std::clamp(edgeSoftness * edgeSoftness, 0.01f, 1.0f);
			data.ProceduralSunHaloFalloff = 100.0f / (std::max(1.0f - diskRadius * diskRadius, minHaloFalloffFactor) * glowCurve);
			data.ProceduralSunHaloIntensity = std::max(settingManager.GetInterpolatedTimeOfDayValue("GlowIntensity", "PROCEDURALSUN"), 0.0f);
			data.ProceduralSunRadianceLimit = a_radianceLimit;
		}

		return data;
	}
}

namespace
{
	RE::NiColor Desaturate(const RE::NiColor& a_color, float a_amount) noexcept
	{
		const float gray = (a_color.r + a_color.g + a_color.b) / 3.0f;
		const auto channel = [&](float value) { return std::max(std::lerp(value, gray, a_amount), 0.0f); };
		return { channel(a_color.r), channel(a_color.g), channel(a_color.b) };
	}

	// BSDFLightShader raises the light colour to 2.2 before applying dimmer and HDR scale.
	// Replace the preset's gain with its encoded value. Leave the weather colour and curve alone.
	RE::NiColor EncodeSunGain(const RE::NiColor& a_graded, const WorldSettings::ColorGrade& a_grade) noexcept
	{
		const auto channel = [&](float value, float tint) {
			const float gain = tint * a_grade.intensity;
			if (gain == 1.0f)
				return value;
			return gain > 0.0f ? value * std::pow(gain, 1.0f / 2.2f - 1.0f) : 0.0f;
		};
		return { channel(a_graded.r, a_grade.filter.x), channel(a_graded.g, a_grade.filter.y), channel(a_graded.b, a_grade.filter.z) };
	}
}

RE::NiColor WorldSettings::ColorGrade::Apply(const RE::NiColor& a_color, float a_scale) const noexcept
{
	const auto power = [&](float value) {
		const float v = std::max(value * a_scale, 0.0f);
		return curve == 1.0f ? v : std::pow(v, curve);
	};
	const auto color = Desaturate({ power(a_color.r), power(a_color.g), power(a_color.b) }, desaturation);
	const auto channel = [&](float v, float tint) { return std::lerp(v, 1.0f, filterAmount) * tint * intensity / a_scale; };
	return { channel(color.r, filter.x), channel(color.g, filter.y), channel(color.b, filter.z) };
}

void WorldSettings::ApplyGodrays(RE::NVGodrays::MediumSettings& a_medium, RE::NVGodrays::PostprocessSettings& a_post) const noexcept
{
	if (!enableEffect || originalObjects)
		return;
	if (!interior || godrayIntensity > 0.0f)
		a_post.intensity *= godrayIntensity;
	if (!filterGodrays || interior)
		return;
	// FO4 applies the ray tint to all three atmospheric scattering coefficients.
	const auto& data = perFrame;
	const auto& tint = data.VolumetricRaysColorFilter;
	const auto filter = [&](RE::NiPoint3& v) {
		const float mean = (v.x + v.y + v.z) / 3.0f;
		const auto channel = [&](float c, float t) { return std::max(0.0f, std::lerp(c, mean, data.VolumetricRaysDesaturation) * t); };
		v = { channel(v.x, tint[0]), channel(v.y, tint[1]), channel(v.z, tint[2]) };
	};
	filter(a_medium.airScatter);
	filter(a_medium.forwardScatter);
	filter(a_medium.backScatter);
}

void WorldSettings::ApplySky(RE::Sky& a_sky, float a_sunlightScale, bool a_nightLight, float a_moonWeight) const noexcept
{
	if (!enableEffect)
		return;
	using enum RE::TESWeather::ColorTypes;
	auto& colors = a_sky.skyColor;
	// The sky gradient is independent of object processing.
	if (skyEnabled) {
		colors[kSkyUpper] = Desaturate(gradientTop.Apply(colors[kSkyUpper]), gradientDesaturation);
		colors[kSkyLower] = Desaturate(gradientMiddle.Apply(colors[kSkyLower]), gradientDesaturation);
		colors[kHorizon] = Desaturate(gradientHorizon.Apply(colors[kHorizon]), gradientDesaturation);
	}
	if (originalObjects)
		return;

	const auto mean = [](const RE::NiColor& c) { return (c.r + c.g + c.b) / 3.0f; };
	const auto scale = [](RE::NiColor& c, float amount) { c = { c.r * amount, c.g * amount, c.b * amount }; };
	const float rawSun = mean(colors[kSunlight]);
	const float sunScale = std::isfinite(a_sunlightScale) && a_sunlightScale > 1e-3f ? a_sunlightScale : 1.0f;
	const auto& light = a_nightLight ? nightLight : sunlight;
	const auto graded = light.Apply(colors[kSunlight], sunScale);
	colors[kSunlight] = EncodeSunGain(graded, light);
	const float total = rawSun + mean(colors[kAmbient]);
	const float sunShare = !interior && total > 1e-4f ? rawSun / total : 0.0f;
	const float ratio = rawSun > 1e-4f ? mean(graded) / rawSun : 1.0f;
	scale(colors[kEffectLighting], std::clamp(std::lerp(ambient, ratio, sunShare), 0.25f, 8.0f));
	// FO4 has low and high fog colours at both ends of the distance ramp.
	for (auto index : { kFogNear, kFogFar, kFogHighNear, kFogHighFar })
		colors[index] = fog.Apply(colors[index]);

	if (!skyEnabled)
		return;
	colors[kSun] = sun.Apply(colors[kSun]);
	ColorGrade litMoon = moon;
	if (a_moonWeight > 0.0f) {
		litMoon.intensity = std::lerp(moon.intensity, nightMoon.intensity, a_moonWeight);
		litMoon.desaturation = std::lerp(moon.desaturation, nightMoon.desaturation, a_moonWeight);
		litMoon.filter = float3::Lerp(moon.filter, nightMoon.filter, a_moonWeight);
	}
	// The moon texture receives MoonCurve in the sky shader. Its glare is only tinted here.
	litMoon.curve = 1.0f;
	colors[kMoonGlare] = litMoon.Apply(colors[kMoonGlare]);
	scale(colors[kSunGlare], glare);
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

	const auto value = [&](std::string_view key, std::string_view group = "ENVIRONMENT") {
		return settingManager.GetInterpolatedTimeOfDayValue(key, group);
	};
	const auto color = [&](std::string_view key, std::string_view group = "ENVIRONMENT") {
		return settingManager.GetInterpolatedColorTimeOfDayValue(key, group);
	};
	const auto night = [&](std::string_view key, std::string_view group = "ENVIRONMENT") {
		return settingManager.GetValue<TimeOfDayValue>(key, group)[TimeOfDayValue::Night];
	};
	const auto nightColor = [&](std::string_view key, std::string_view group) {
		return settingManager.GetValue<ColorTimeOfDayValue>(key, group)[ColorTimeOfDayValue::Night];
	};
	settings->interior = commonData.eInteriorFactor != 0.0f;
	if (a_enableEffect) {
		settings->originalObjects = settingManager.GetValue<bool>("UseOriginalObjectsProcessing", "EFFECT");
		settings->sunRays = settingManager.GetValue<bool>("EnableSunRays", "EFFECT");
		settings->moonRays = settingManager.GetValue<bool>("EnableMoonRays", "EFFECT");
		settings->lighting = E11Lighting::Resolve(settingManager, settings->interior);
		if (!settings->originalObjects)
			settings->materials = E11Materials::Resolve(settingManager, settings->interior);
	}
	settings->sunlight = { value("DirectLightingCurve"), value("DirectLightingDesaturation"), value("DirectLightingIntensity"),
		color("DirectLightingColorFilter"), value("DirectLightingColorFilterAmount") };
	settings->nightLight = { night("DirectLightingCurve"), night("DirectLightingDesaturation"), night("DirectLightingIntensity"),
		nightColor("DirectLightingColorFilter", "ENVIRONMENT"), night("DirectLightingColorFilterAmount") };
	settings->ambient = value("AmbientLightingIntensity");
	settings->ambientDesaturation = value("AmbientLightingDesaturation");
	settings->fog = { value("FogColorCurve"), 0.0f, value("FogColorMultiplier"), color("FogColorFilter"), value("FogColorFilterAmount") };
	settings->fogAmount = std::max(value("FogAmountMultiplier"), 1e-4f);
	settings->fogPower = value("FogCurveMultiplier");
	settings->fogDistanceFade = value("DistanceFade", "FOG");
	settings->fogVerticalFade = value("VerticalFade", "FOG");
	settings->fogDistanceColor = value("DistanceColorMultiplier", "FOG");
	settings->fogVerticalColor = value("VerticalColorMultiplier", "FOG");
	settings->fogSunIntensity = value("SunIntensity", "FOG");
	settings->fogSunDesaturation = value("SunDesaturation", "FOG");
	settings->fogSunFilter = color("SunColorFilter", "FOG");
	settings->godrayIntensity = value("Intensity", "GAMEVOLUMETRICRAYS");
	settings->filterGodrays = settingManager.GetValue<bool>("ApplyFilter", "GAMEVOLUMETRICRAYS");
	settings->skyEnabled = settingManager.GetValue<bool>("Enable", "SKY");
	settings->sun = { 1.0f, value("SunDesaturation", "SKY"), value("SunIntensity", "SKY"), color("SunColorFilter", "SKY") };
	settings->moon = { value("MoonCurve", "SKY"), value("MoonDesaturation", "SKY"), value("MoonIntensity", "SKY"), color("MoonColorFilter", "SKY") };
	settings->nightMoon = { night("MoonCurve", "SKY"), night("MoonDesaturation", "SKY"), night("MoonIntensity", "SKY"), nightColor("MoonColorFilter", "SKY") };
	settings->glare = value("GlowIntensity", "SUNGLARE");
	settings->cloudOpacity = value("CloudsOpacity", "SKY");
	const float gradient = value("GradientIntensity", "SKY");
	settings->gradientDesaturation = value("GradientDesaturation", "SKY");
	settings->gradientTop = { value("GradientTopCurve", "SKY"), 0.0f, gradient * value("GradientTopIntensity", "SKY"), color("GradientTopColorFilter", "SKY") };
	settings->gradientMiddle = { value("GradientMiddleCurve", "SKY"), 0.0f, gradient * value("GradientMiddleIntensity", "SKY"), color("GradientMiddleColorFilter", "SKY") };
	settings->gradientHorizon = { value("GradientHorizonCurve", "SKY"), 0.0f, gradient * value("GradientHorizonIntensity", "SKY"), color("GradientHorizonColorFilter", "SKY") };

	settings->pointLighting.curve = settingManager.GetInterpolatedTimeOfDayValue("PointLightingCurve", "ENVIRONMENT");
	settings->pointLighting.desaturation = settingManager.GetInterpolatedTimeOfDayValue("PointLightingDesaturation", "ENVIRONMENT");
	settings->pointLighting.intensity = settingManager.GetInterpolatedTimeOfDayValue("PointLightingIntensity", "ENVIRONMENT");

	// The fullscreen rays are separate from both object shading and the game's NVGodrays.
	const bool volume = a_enableEffect && settingManager.GetValue<bool>("EnableVolumetricRays", "EFFECT");
	settings->perFrame = GetCommonBufferData(a_enableEffect && !settings->originalObjects, volume, a_radianceLimit);

	published.store(std::move(settings), std::memory_order_release);
}

void WorldSettings::Clear()
{
	published.store(neutral, std::memory_order_release);
}
