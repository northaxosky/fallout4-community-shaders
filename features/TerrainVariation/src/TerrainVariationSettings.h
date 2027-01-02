#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::terrain_variation
{
	struct Settings
	{
		bool enableMeshSupport = true;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "enableMeshSupport", "Enable Mesh Support", &Settings::enableMeshSupport }.Help("Also hides repeating textures on cliffs and rocks that use ground textures.") }
	};
}
