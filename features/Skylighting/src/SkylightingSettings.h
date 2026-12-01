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
		// Batches opaque static occluders instead of one engine draw each.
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
			settings::Field{ "MaxZenith", "Max Zenith Angle", &Settings::MaxZenith, settings::Range{ 0.0f, kMaxZenithLimit } }.Help("Smaller angles create a more focused top-down shadow."),
			settings::Field{ "MinDiffuseVisibility", "Diffuse Min Visibility", &Settings::MinDiffuseVisibility, settings::Range{ 0.01f, 1.0f } },
			settings::Field{ "MinSpecularVisibility", "Specular Min Visibility", &Settings::MinSpecularVisibility, settings::Range{ 0.01f, 1.0f } },
			settings::Field{ "BatchOccluders", "Batch Occluder Draws", &Settings::BatchOccluders }.Help("Draws opaque static occluders in a few batched calls. Off uses one engine draw each."),
			settings::Field{ "StillCaptureInterval", "Still Capture Interval", &Settings::StillCaptureInterval, settings::Range{ 1u, 32u } }.Help("Frames between sky occlusion captures once the probes have settled and the camera stays in one probe cell. 1 captures every frame."),
			settings::Field{ "BatchValidationInterval", "Batch Validation Interval", &Settings::BatchValidationInterval, settings::Range{ 0u, 3600u } }.Help("Every Nth capture also renders the batchable occluders through the engine and the batch, logs the texels that differ, and checks the occluder scene against the engine's set. 0 is off.") }
	};
}
