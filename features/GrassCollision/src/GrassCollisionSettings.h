#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::grass_collision
{
	struct Settings
	{
		bool EnableGrassCollision = true;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "EnableGrassCollision", "Enable Grass Collision", &Settings::EnableGrassCollision } }
	};
}
