#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::effects11
{
	struct Settings
	{
		float Brightness = 1.0f;
		float GammaCurve = 1.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "Brightness", "Brightness", &Settings::Brightness, settings::Range{ 0.0f, 10000.0f } },
			settings::Field{ "GammaCurve", "Gamma curve", &Settings::GammaCurve, settings::Range{ 1.0f, 2.2f } } }
	};
}
