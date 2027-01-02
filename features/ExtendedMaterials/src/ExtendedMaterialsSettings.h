#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::extended_materials
{
	// FO4: Complex Material is unported, so it has no key.
	struct Settings
	{
		bool EnableParallax = true;
		bool EnableTerrain = true;
		bool EnableHeightBlending = true;
		bool EnableShadows = true;
		bool EnableParallaxWarpingFix = true;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "EnableParallax", "Enable Parallax", &Settings::EnableParallax }.Help("Adds depth to objects whose textures support it."),
			settings::Field{ "EnableTerrain", "Enable Terrain Parallax", &Settings::EnableTerrain }.Help("Adds depth to terrain textures that have a height map. Others stay flat."),
			settings::Field{ "EnableHeightBlending", "Enable Terrain Height Blending", &Settings::EnableHeightBlending }.Help("Blends ground textures by height, so stones poke through dirt."),
			settings::Field{ "EnableShadows", "Enable Shadows", &Settings::EnableShadows }.Help("Lets the added depth cast soft sun shadows. Cheap."),
			settings::Field{ "EnableParallaxWarpingFix", "Enable Parallax Warping Fix", &Settings::EnableParallaxWarpingFix }.Help("Stops textures from stretching on curved surfaces.") }
	};
}
