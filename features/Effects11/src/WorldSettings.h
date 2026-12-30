#pragma once

#include "MaterialSettings.h"
#include "RE/N/NiColor.h"
#include "Render/PresetLighting.h"
#include "Render/SharedFeatureData.h"

#include <cstdint>
#include <memory>

namespace RE
{
	class Sky;
	namespace NVGodrays
	{
		struct MediumSettings;
		struct PostprocessSettings;
	}
}

/** @brief One frame's preset values for the world hooks and shaders. Never changes once published, so any thread can keep it. */
struct WorldSettings
{
	/** @brief Point light settings, resolved once per frame since the light override runs per light. */
	struct PointLightingParams
	{
		float curve = 1.0f;
		float desaturation = 0.0f;
		float intensity = 1.0f;
	};

	struct ColorGrade
	{
		float curve = 1.0f;
		float desaturation = 0.0f;
		float intensity = 1.0f;
		float3 filter{ 1.0f, 1.0f, 1.0f };
		float filterAmount = 0.0f;

		RE::NiColor Apply(const RE::NiColor& a_color, float a_scale = 1.0f) const noexcept;
	};

	ColorGrade sunlight, nightLight, moon, nightMoon, sun, fog, gradientTop, gradientMiddle, gradientHorizon;
	float ambient = 1.0f;
	float ambientDesaturation = 0.0f;
	float gradientDesaturation = 0.0f;
	float glare = 1.0f;
	float cloudOpacity = 1.0f;
	float fogAmount = 1.0f;
	float fogPower = 1.0f;
	float fogDistanceFade = 1.0f;
	float fogVerticalFade = 1.0f;
	float fogDistanceColor = 1.0f;
	float fogVerticalColor = 1.0f;
	float fogSunIntensity = 1.0f;
	float fogSunDesaturation = 0.0f;
	float3 fogSunFilter{ 1.0f, 1.0f, 1.0f };
	float godrayIntensity = 1.0f;
	bool filterGodrays = false;
	bool sunRays = false, moonRays = false;
	bool skyEnabled = true;
	bool interior = false;
	bool originalObjects = false;
	cs::render::PresetLighting lighting;
	E11Materials::Settings materials;

	// FO4 can call UpdateColors on a worker. Only the render thread reads the editable settings.
	void ApplyGodrays(RE::NVGodrays::MediumSettings& a_medium, RE::NVGodrays::PostprocessSettings& a_post) const noexcept;
	void ApplySky(RE::Sky& a_sky, float a_sunlightScale, bool a_nightLight, float a_moonWeight) const noexcept;

	uint32_t frame = 0;  ///< Engine frame the values belong to
	bool enableEffect = false;
	float timeOfDay1[4]{};  ///< Weights indexed by TimeOfDay1Index
	float timeOfDay2[4]{};  ///< Weights indexed by TimeOfDay2Index
	uint32_t currentWeatherID = 0;
	uint32_t previousWeatherID = 0;
	float weatherBlend = 0.0f;  ///< 0 is the previous weather, 1 the current one
	PointLightingParams pointLighting;
	cs::render::ENBSettings perFrame{};  ///< The shared enbSettings block

	/** @brief The last published settings, never null. Callable from any thread. */
	static std::shared_ptr<const WorldSettings> Get();
	/**
	 * @brief Publishes the frame's values; render thread only, after the setting and effect managers were updated for it.
	 * @param a_radianceLimit The highest radiance the main target can store.
	 */
	static void Publish(uint32_t a_frame, bool a_enableEffect, float a_radianceLimit);
	/** @brief Publishes the neutral settings of a frame no preset drives. */
	static void Clear();
};
