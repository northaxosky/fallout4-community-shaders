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
			settings::Field{ "CanopyOcclusion", "Canopy Occlusion", &Settings::CanopyOcclusion, settings::Range{ 0.0f, 1.0f } }.Help("Darkens grass toward the root of each plant, where the blades above block sunlight and sky. Zero disables it; 1 leaves roots almost unlit."),
			settings::Field{ "ClumpShading", "Clump Shading", &Settings::ClumpShading, settings::Range{ 0.0f, 1.0f } }.Help("Rounds grass lighting toward the plant's dome shape and darkens the side facing away from a light. Zero disables it."),
			settings::Field{ "BasicGrassBrightness", "Brightness", &Settings::BasicGrassBrightness, settings::Range{ 0.0f, 1.0f } }.Help("Darkens vanilla grass textures, near and far. 1 keeps them as authored. PBR grass keeps its material's color.") }
	};
}
