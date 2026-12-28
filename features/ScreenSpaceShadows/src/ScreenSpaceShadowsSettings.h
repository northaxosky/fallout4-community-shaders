#pragma once

#include "ScreenSpaceShadowsMath.h"
#include "Settings/SettingsSchema.h"

#include <cstdint>
#include <tuple>

namespace cs::features::sss_settings
{
	struct Settings
	{
		float SurfaceThickness = 0.02f;
		float BilinearThreshold = 0.02f;
		float ShadowContrast = 1.0f;
		std::uint32_t SampleCount = 1;
		bool LocalContactEnable = true;
		float LocalContactStrength = 1.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "SurfaceThickness", "Assumed thickness of surfaces for shadow detection.", &Settings::SurfaceThickness, settings::Range{ 0.005f, 0.05f } },
			settings::Field{ "BilinearThreshold", "Depth threshold for edge detection during bilinear interpolation.", &Settings::BilinearThreshold, settings::Range{ 0.02f, 1.0f } },
			settings::Field{ "ShadowContrast", "Contrast boost for the shadow transition.", &Settings::ShadowContrast, settings::Range{ 0.0f, 4.0f } },
			settings::Field{ "SampleCount", "Resolution-adaptive shadow ray sample-count multiplier.", &Settings::SampleCount,
				settings::Range{ sss_math::kMinSampleMultiplier, sss_math::kMaxSampleMultiplier } },
			settings::Field{ "LocalContactEnable", "Traces the depth buffer toward nearby lights to darken them with small contact detail. Needs Light Limit Fix. Costs GPU time.", &Settings::LocalContactEnable },
			settings::Field{ "LocalContactStrength", "How dark the contact shadows of local lights get.", &Settings::LocalContactStrength, settings::Range{ 0.0f, 1.0f } } }
	};
}
