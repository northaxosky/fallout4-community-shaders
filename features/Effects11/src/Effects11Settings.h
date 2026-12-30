#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::effects11
{
	struct Settings
	{
		float Brightness = 1.0f;
		float GammaCurve = 1.0f;
		bool UseOriginalPostProcessing = false;
		bool EnablePostPassShader = false;
		bool UseOriginalColorFilter = true;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "Brightness", "Brightness", &Settings::Brightness, settings::Range{ 0.0f, 10000.0f } },
			settings::Field{ "GammaCurve", "Gamma curve", &Settings::GammaCurve, settings::Range{ 1.0f, 2.2f } },
			settings::Field{ "UseOriginalPostProcessing", "Use original post-processing", &Settings::UseOriginalPostProcessing }
				.Help("Run ORIGINALPOSTPROCESS if the effect provides it. Otherwise let the game draw the frame."),
			settings::Field{ "EnablePostPassShader", "Enable post-pass", &Settings::EnablePostPassShader }
				.Help("Run Effects11PostPass.fx on the selected technique's output before the game applies its fade."),
			settings::Field{ "UseOriginalColorFilter", "Use game color filter", &Settings::UseOriginalColorFilter }
				.Help("Apply the game's color lookup table after the effect. Turn off if the effect already grades the image.") }
	};
}
