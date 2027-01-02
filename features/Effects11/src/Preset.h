#pragma once

#include "Render/PresetLighting.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace RE
{
	class ImageSpaceBaseData;
}

namespace cs::engine
{
	struct WorldCameraRecord;
}

namespace cs::features::effects
{
	using Vector = std::array<float, 4>;

	class Ini
	{
	public:
		Ini() = default;
		void Set(std::string a_section, std::string a_key, std::string a_value);
		void Merge(const Ini& a_changes);
		void Save(const std::filesystem::path& a_path) const;
		bool Active() const;
		static std::optional<bool> ParseFlag(const std::string& a_value);
		explicit Ini(const std::filesystem::path& a_path);
		std::string Get(std::string a_section, std::string a_key) const;
		bool Flag(std::string a_section, std::string a_key, bool a_default = false) const;
		int Integer(std::string a_section, std::string a_key, int a_default) const;
		float Number(std::string a_section, std::string a_key, float a_default) const;
		std::array<float, 3> Filter(const std::string& a_section, const std::string& a_key, std::array<float, 3> a_default) const;
		std::map<std::string, std::map<std::string, std::string>> sections;
	};

	struct Cursor
	{
		Vector position{ 0.5f, 0.5f, 0, 0 };
		Vector clicks{ 0.5f, 0.5f, 0.5f, 0.5f };
		void Update(float x, float y, float width, float height, unsigned down, unsigned pressed);
	};

	struct Frame
	{
		std::uint32_t number = 0;
		std::uint32_t current = 0;
		std::uint32_t previous = 0;
		float transition = 1;
		float hour = 12;
		bool interior = false;
		bool reset = false;
		Vector timer{};
		Vector lightParameters{};
		Cursor cursor;
		// Fallout 4 cinematic rows. Use a neutral exposure and grade until image-space data is available.
		std::array<Vector, 7> params{ Vector{}, Vector{ 1, 1, 1, 0 }, Vector{ 1, 0, 1, 1 }, Vector{},
			Vector{ 1, 1, 1, 1 }, Vector{}, Vector{ 1, 1, 1, 1 } };
		void SetImageSpace(const RE::ImageSpaceBaseData& a_data, float a_widthRatio, float a_heightRatio);
		std::uint32_t world = 0, location = 0, lightingTemplate = 0;
		std::uint32_t roomTemplate = 0, previousTemplate = 0;
		float roomTransition = 1;
		std::optional<std::array<Vector, 11>> camera;
		float fadeAmount = 0;
		float fieldOfView = 0;
		void SetCamera(const engine::WorldCameraRecord& a_record);
		void SetSun(const engine::WorldCameraRecord& a_record, const Vector& a_disc);
	};

	struct SkinField
	{
		const char* key;
		float render::SkinLayers::* value;
		float fallback, low, high;
	};

	inline constexpr SkinField kSkinFields[]{
		{ "Radius", &render::SkinLayers::radius, 1, 0, 100 },
		{ "Amount", &render::SkinLayers::amount, 1, 0, 1 },
		{ "SubdermalTranslucency", &render::SkinLayers::translucency, 0, 0, 1 },
		{ "SubdermalPhase", &render::SkinLayers::phase, 0, -0.999f, 0.999f },
		{ "EpidermalAmount", &render::SkinLayers::outer, 1, 0, 100 },
		{ "SubdermalAmount", &render::SkinLayers::inner, 1, 0, 100 },
		{ "EpidermalDiffuseSaturation", &render::SkinLayers::outerSaturation, 0, -1, 1 },
		{ "SubdermalDiffuseSaturation", &render::SkinLayers::innerSaturation, 0, -1, 1 },
		{ "EpidermalMix", &render::SkinLayers::outerMix, 1, 0, 1 },
		{ "SubdermalMix", &render::SkinLayers::innerMix, 1, 0, 1 }
	};

	struct Lighting
	{
		float intensity = 1, curve = 1, desaturation = 0, filterAmount = 0, ambientDesaturation = 0;
		float specular = 1, power = 1;
		float pointIntensity = 1, pointCurve = 1, pointDesaturation = 0;
		float skyTop = 0, skyBottom = 0;
		float gradient = 1, gradientDesaturation = 0;
		std::array<float, 3> filter{ 1, 1, 1 };
	};

	struct Fog
	{
		float intensity = 1, curve = 1, amount = 1, power = 1, filterAmount = 0;
		float sun = 1, desaturation = 0;
		float distanceFade = 1, verticalFade = 1, distanceColor = 1, verticalColor = 1;
		std::array<float, 3> filter{ 1, 1, 1 }, sunFilter{ 1, 1, 1 };
	};

	struct GradientBand
	{
		float intensity = 1, curve = 1;
		std::array<float, 3> filter{ 1, 1, 1 };
	};

	struct GradientKeys
	{
		const char* intensity;
		const char* curve;
		const char* filter;
	};

	inline constexpr GradientKeys kGradientKeys[]{
		{ "GradientHorizonIntensity", "GradientHorizonCurve", "GradientHorizonColorFilter" },
		{ "GradientMiddleIntensity", "GradientMiddleCurve", "GradientMiddleColorFilter" },
		{ "GradientTopIntensity", "GradientTopCurve", "GradientTopColorFilter" }
	};

	struct CloudSettings
	{
		float intensity = 1, curve = 1, desaturation = 0, opacity = 1;
		std::array<GradientBand, 3> bands{};
		float stars = 1, starCurve = 1;
		float sunDesaturation = 0, moon = 1, moonCurve = 1, moonDesaturation = 0;
		float glare = 1, glow = 0.4f, glowCurve = 10, gradientCurve = 4;
		std::array<float, 3> sunFilter{ 1, 1, 1 }, moonFilter{ 1, 1, 1 };
		float edge = 0, alphaBoost = 0, moonEdge = 2, sun = 1;
		std::array<float, 3> filter{ 1, 1, 1 };
	};

	struct Scattering
	{
		float thickness = 1, horizon = 0.5f, intensity = 1, amount = 0;
		float dustVolume = 0.2f, dustDensity = 0.2f, darkening = 0, shadow = 0.3f;
		float fromSun = 0, glow = 0, glowRange = 0.2f, sunGlow = 0, sunRange = 0.2f;
		float moonGlow = 0, moonRange = 0.2f, multiplier = 0, minimum = 0.1f;
		float moonLight = 0, density = 1, desaturation = 0, forward = 0;
		std::array<float, 3> color{ 1, 1, 1 };
	};

	struct ScatteringField
	{
		const char* key;
		float Scattering::* value;
		float low, high;
	};

	inline constexpr ScatteringField kScatteringFields[]{
		{ "AtmosphereThickness", &Scattering::thickness, 0.05f, 100 },
		{ "HorizonRange", &Scattering::horizon, 0, 1 },
		{ "Intensity", &Scattering::intensity, 0, 30000 },
		{ "Amount", &Scattering::amount, 0, 1 },
		{ "DustVolume", &Scattering::dustVolume, 0, 1 },
		{ "DustDensity", &Scattering::dustDensity, 0, 1 },
		{ "DustDarkening", &Scattering::darkening, 0, 1 },
		{ "ShadowAmount", &Scattering::shadow, 0, 1 },
		{ "ColorFromSun", &Scattering::fromSun, 0, 1 },
		{ "AirGlowIntensity", &Scattering::glow, 0, 30000 },
		{ "AirGlowRange", &Scattering::glowRange, 0.05f, 1 },
		{ "SunGlowIntensity", &Scattering::sunGlow, 0, 30000 },
		{ "SunGlowRange", &Scattering::sunRange, 0.05f, 1 },
		{ "MoonGlowAmount", &Scattering::moonGlow, 0, 1 },
		{ "MoonGlowRange", &Scattering::moonRange, 0.1f, 1 },
		{ "CloudsLightingSunMultiplier", &Scattering::multiplier, 0, 100 },
		{ "CloudsLightingSunMinIntensity", &Scattering::minimum, 0, 100 },
		{ "CloudsLightingMoonIntensity", &Scattering::moonLight, 0, 30000 },
		{ "CloudsLightingDensity", &Scattering::density, 0, 10 },
		{ "CloudsLightingDesaturation", &Scattering::desaturation, -1, 1 },
		{ "CloudsLightingForwardScattering", &Scattering::forward, 0, 5 }
	};

	struct MaterialSettings
	{
		float particles = 1, direct = 1, ambient = 1, point = 1;
		float fire = 1, fireCurve = 1, sprite = 1, spriteCurve = 1;
		float stretch = 1, transparency = 0, brightness = 1, refraction = 0;
		float rays = 1;
		float motionBlur = 0, splash = 0;
		std::array<float, 3> rayTint{ 1, 1, 1 };
		float volume = 1, volumeCurve = 1, opacity = 1;
		std::array<float, 3> tint{ 1, 1, 1 }, volumeTint{ 1, 1, 1 };
	};

	struct MaterialField
	{
		const char* section;
		const char* key;
		const char* label;
		float MaterialSettings::* value;
		float low, high;
	};

	inline constexpr MaterialField kMaterialFields[]{
		{ "particle", "Intensity", "Particle intensity", &MaterialSettings::particles, 0, 30000 },
		{ "particle", "LightingInfluence", "Particle lighting", &MaterialSettings::direct, 0, 10 },
		{ "particle", "AmbientInfluence", "Particle ambient light", &MaterialSettings::ambient, 0, 10 },
		{ "particle", "PointLightingInfluence", "Particle point lights", &MaterialSettings::point, 0, 10 },
		{ "fire", "Intensity", "Fire intensity", &MaterialSettings::fire, 0, 30000 },
		{ "fire", "Curve", "Fire curve", &MaterialSettings::fireCurve, 0.1f, 8 },
		{ "lightsprite", "Intensity", "Light sprite intensity", &MaterialSettings::sprite, 0, 30000 },
		{ "lightsprite", "Curve", "Light sprite curve", &MaterialSettings::spriteCurve, 0.1f, 8 },
		{ "rain", "MotionStretch", "Rain streak length", &MaterialSettings::stretch, 0, 1 },
		{ "rain", "MotionTransparency", "Rain transparency", &MaterialSettings::transparency, 0, 1 },
		{ "gamevolumetricrays", "Intensity", "Godray intensity", &MaterialSettings::rays, 0, 30000 },
		{ "rain", "RefractionFactor", "Rain refraction", &MaterialSettings::refraction, 0, 1 },
		{ "rain", "Brightness", "Rain brightness", &MaterialSettings::brightness, 0, 30000 },
		{ "rain", "MotionBluriness", "Streak blur", &MaterialSettings::motionBlur, 0, 1 },
		{ "rain", "WaterSplashAmount", "Water splash strength", &MaterialSettings::splash, 0, 10 },
		{ "volumetricfog", "Intensity", "Fog volume intensity", &MaterialSettings::volume, 0, 30000 },
		{ "volumetricfog", "Curve", "Fog volume curve", &MaterialSettings::volumeCurve, 0.1f, 8 },
		{ "volumetricfog", "Opacity", "Fog volume opacity", &MaterialSettings::opacity, 0, 1 }
	};

	struct Environment
	{
		// Both WEATHER000 and an unmapped ID are exposed as zero to the shader.
		std::array<unsigned, 2> groups{ UINT32_MAX, UINT32_MAX };
		Vector weather{};
		Vector time1{};
		Vector time2{};
		float daylight = 0;
		float ambient = 1, waves = 1, flare = 1, waterBrightness = 1;
		Lighting light;
		render::PresetLighting lighting;
		Fog fog;
		CloudSettings clouds;
		MaterialSettings materials;
		Scattering scattering;
		Vector amounts{};
		Vector adaptation{};
		Vector focus{};
	};

	struct ColorCorrection
	{
		bool palette = false;
		bool procedural = false;
	};

	struct Preset
	{
		explicit Preset(const std::filesystem::path& a_root, const Ini& a_changes = {});
		Environment Evaluate(const Frame& a_frame) const;
		std::filesystem::path folder;
		std::vector<std::string> stages;
		std::map<std::uint32_t, unsigned> weather;
		bool originalBloom, originalAdaptation, originalColorFilter, disableGameDepthOfField;
		ColorCorrection correction;
		float brightness, gamma;
		Vector adaptation;
		float apertureTime, focusTime;
		bool sky, cloudEdges, water, scattering, moonLight, scatterEdges;
		std::array<render::PresetLighting, 2> lighting{};
		float sunSpecular, fresnelMin, fresnelMax, fresnelPower, reflection;
		float edgeClamp, edgeFadePower;
		bool animatedStars, displacement, parallax;
		bool filterRays, reflections, puddles;
		bool originalObjects, dither, nightShadows;
		bool visorDrops, supersample, originalTexture;
		bool selfReflection, dispersion;
		float dispersionAmount, flatness;
		int displacementQuality;
		int reflectionQuality;
		std::optional<bool> caustics;
		float causticsAmount;
		bool proceduralSun, proceduralGradient, drops, forceOpacity;
		float sunSize, sunEdge;
		float starTime, starDensity, starIntensity;
		float muddiness, sunLighting, reflectionBlur;
		struct Amounts
		{
			std::array<float, 8> bloom{}, lens{}, ambient{}, waves{}, flare{};
			std::array<float, 8> waterBrightness{};
			std::array<render::SkinLayers, 2> layers{};
			std::array<Lighting, 8> light{};
			std::array<float, 8> minimum{};
			std::array<Fog, 8> fog{};
			std::array<CloudSettings, 8> clouds{};
			std::array<MaterialSettings, 8> materials{};
			std::array<float, 8> skyScale{}, cloudOpacity{};
			std::array<Scattering, 8> scattering{};
		};
		Amounts base{};
		std::map<unsigned, Amounts> overrides;
		std::map<unsigned, Ini> weatherSettings;
		std::map<std::pair<unsigned, unsigned>, unsigned> locations;
		float dawn, sunrise, day, sunset, dusk, night;
	};

	std::filesystem::path WeatherFile(const Ini& a_list, const std::string& a_section);
	std::vector<std::filesystem::path> Discover(const std::filesystem::path& a_root);
}
