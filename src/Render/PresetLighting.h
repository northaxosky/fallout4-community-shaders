#pragma once

#include <optional>

namespace cs::render
{
	// Render-thread values for one shared-data pack. Missing switches leave
	// independently configured features in control.
	struct SkinLayers
	{
		float radius = 0, amount = 0, translucency = 0, phase = 0;
		float outer = 0, inner = 0;
		float outerSaturation = 0, innerSaturation = 0;
		float outerMix = 0, innerMix = 0;
		bool operator==(const SkinLayers&) const = default;
	};

	struct PresetLighting
	{
		std::optional<bool> occlusion, shadows, skylighting, cloudShadows, skin;
		std::optional<bool> imageBased, waterEffects;
		std::optional<bool> complexParallax, extendedMaterials, complexFilter;
		std::optional<bool> complexOcclusion;
		bool firstPersonShadows = false;
		int shadowQuality = -1;
		int samplingQuality = -1;
		int sourceMip = -1;
		int blur = -1;
		int parallaxQuality = -1;
		std::optional<float> cloudOpacity;
		float skyScale = 0;
		SkinLayers layers;
		float minimum = 0;
		float intensity = 1;
		float amount = 1;
		float indirect = 0;
		float samplingRange = 1;
		bool combined = false;
		bool selfIntersecting = true;
		// Fractional preset scale. Unlike modes 0, 1 and 2, this is not a depth mip.
		static constexpr int kThreeQuarter = 3;
		int resolution = -1;
		bool operator==(const PresetLighting&) const = default;
	};
}
