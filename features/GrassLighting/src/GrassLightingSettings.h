#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::grass_lighting
{
	struct Settings
	{
		float CanopyOcclusion = 0.5f;
		float ClumpShading = 0.5f;
		float BasicGrassBrightness = 1.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "CanopyOcclusion", "Canopy Occlusion", &Settings::CanopyOcclusion, settings::Range{ 0.0f, 1.0f } }.Help("Darkens grass near the ground, where less light gets in. 0 is off, 1 is almost black."),
			settings::Field{ "ClumpShading", "Clump Shading", &Settings::ClumpShading, settings::Range{ 0.0f, 1.0f } }.Help("Lights each clump like a round bush, darker on the side away from the light. 0 is off."),
			settings::Field{ "BasicGrassBrightness", "Brightness", &Settings::BasicGrassBrightness, settings::Range{ 0.0f, 1.0f } }.Help("Makes the game's grass textures darker. 1 leaves them alone. PBR grass ignores this.") }
	};
}
