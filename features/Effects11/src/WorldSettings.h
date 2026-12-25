#pragma once

#include "Render/SharedFeatureData.h"

#include <cstdint>
#include <memory>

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
