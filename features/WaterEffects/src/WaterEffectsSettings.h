#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::water_effects
{
	struct Settings
	{
		float normalMipBias = 1.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "normalMipBias", "Water Normal Mip Bias", &Settings::normalMipBias, settings::Range{ 0.0f, 4.0f } }.Help("Samples water ripple normals from lower mips to reduce shimmer.") }
	};
}
