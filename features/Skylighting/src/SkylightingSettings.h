#pragma once

#include "Settings/SettingsSchema.h"

#include <cstdint>
#include <numbers>

namespace cs::features::skylighting
{
	struct Settings
	{
		float MaxZenith = 3.1415926f / 2.f;  // 90 deg
		float MinDiffuseVisibility = 0.1f;
		float MinSpecularVisibility = 0.1f;
		// Batches static occluders instead of one engine draw each.
		bool BatchOccluders = true;
		std::uint32_t StillCaptureInterval = 8;
		// Debug: every Nth capture diffs the batch against the engine; 0 is off.
		std::uint32_t BatchValidationInterval = 0;
	};

	// Radians; the upstream UI slider and load clamp both span 0 to 90 degrees.
	inline constexpr float kMaxZenithLimit = std::numbers::pi_v<float> / 2.0f;
	static_assert(Settings{}.MaxZenith <= kMaxZenithLimit);

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "MaxZenith", "Max Zenith Angle", &Settings::MaxZenith, settings::Range{ 0.0f, kMaxZenithLimit } }.Help("Lower only counts sky straight above. Higher also counts sky from the sides."),
			settings::Field{ "MinDiffuseVisibility", "Diffuse Min Visibility", &Settings::MinDiffuseVisibility, settings::Range{ 0.01f, 1.0f } },
			settings::Field{ "MinSpecularVisibility", "Specular Min Visibility", &Settings::MinSpecularVisibility, settings::Range{ 0.01f, 1.0f } },
			settings::Field{ "BatchOccluders", "Batch Occluder Draws", &Settings::BatchOccluders }.Help("Draws the objects that block the sky together, which is faster."),
			settings::Field{ "StillCaptureInterval", "Still Capture Interval", &Settings::StillCaptureInterval, settings::Range{ 1u, 32u } }.Help("Frames between sky updates while you stand still. 1 updates every frame."),
			settings::Field{ "BatchValidationInterval", "Batch Validation Interval", &Settings::BatchValidationInterval, settings::Range{ 0u, 3600u } }.Help("For testing. Checks every Nth update against the game's own drawing and logs differences. 0 is off.") }
	};
}
