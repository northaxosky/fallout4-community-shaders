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
			settings::Field{ "enableMeshSupport", "Enable Mesh Support", &Settings::enableMeshSupport }.Help("Applies the tiling fix to meshes that share a texture with the landscape surface or use natural landscape textures, such as dirt cliffs, rocks and mountain slabs. Alpha tested meshes like foliage and decals are never affected.") }
	};
}
