#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::skin
{
	struct Settings
	{
		float Roughness = 0.7f;
		float SecondaryRoughness = 0.35f;
		float SpecularTextureMultiplier = 1.0f;
		float SecondarySpecularStrength = 0.15f;
		float Reflectance = 0.0278f;
		float ExtraEdgeRoughness = 0.25f;
		float BaseColorMultiplier = 1.0f;
		float SSSAmount = 1.0f;
		float WetResponse = 1.0f;
		float Fuzz = 1.0f;
		float FuzzRoughness = 0.35f;
		float FuzzF0 = 0.045f;
		bool DetailEnabled = true;
		float DetailStrength = 0.25f;
		float DetailTiling = 10.0f;
		float BodyTilingMultiplier = 2.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "Roughness", "Primary Roughness", &Settings::Roughness, settings::Range{ 0.0f, 1.0f } }.Help("Roughness of the broad highlight, before the skin's gloss map changes it."),
			settings::Field{ "SecondaryRoughness", "Secondary Roughness", &Settings::SecondaryRoughness, settings::Range{ 0.0f, 1.0f } }.Help("Roughness of the tight, oily highlight."),
			settings::Field{ "SpecularTextureMultiplier", "Specular Texture Multiplier", &Settings::SpecularTextureMultiplier, settings::Range{ 0.0f, 10.0f } }.Help("How much the skin's gloss map changes the primary roughness."),
			settings::Field{ "SecondarySpecularStrength", "Secondary Specular Strength", &Settings::SecondarySpecularStrength, settings::Range{ 0.0f, 1.0f } }.Help("Share of the tight highlight in the mix."),
			settings::Field{ "Reflectance", "Reflectance (F0)", &Settings::Reflectance, settings::Range{ 0.0f, 0.1f } },
			settings::Field{ "ExtraEdgeRoughness", "Extra Edge Roughness", &Settings::ExtraEdgeRoughness, settings::Range{ 0.0f, 1.0f } }.Help("Roughens both highlights where the skin turns away from the camera."),
			settings::Field{ "BaseColorMultiplier", "Base Color Multiplier", &Settings::BaseColorMultiplier, settings::Range{ 0.0f, 2.0f } },
			settings::Field{ "SSSAmount", "Post-process SSS Strength", &Settings::SSSAmount, settings::Range{ 0.0f, 1.0f } }.Help("Scales the Subsurface Scattering blur on skin."),
			settings::Field{ "WetResponse", "Wetness Response", &Settings::WetResponse, settings::Range{ 0.0f, 1.0f } }.Help("Scales the water that Wetness Effects puts on skin."),
			settings::Field{ "Fuzz", "Fuzz Strength", &Settings::Fuzz, settings::Range{ 0.0f, 2.0f } }.Help("Soft light at the edges, as from fine facial hair."),
			settings::Field{ "FuzzRoughness", "Fuzz Roughness", &Settings::FuzzRoughness, settings::Range{ 0.1f, 1.0f } },
			settings::Field{ "FuzzF0", "Fuzz F0", &Settings::FuzzF0, settings::Range{ 0.0f, 0.5f } },
			settings::Field{ "DetailEnabled", "Allow Detail", &Settings::DetailEnabled }.Help("Adds pores from a tiled normal map."),
			settings::Field{ "DetailStrength", "Detail Strength", &Settings::DetailStrength, settings::Range{ -2.0f, 2.0f } },
			settings::Field{ "DetailTiling", "Detail Tiling", &Settings::DetailTiling, settings::Range{ 0.1f, 100.0f } },
			settings::Field{ "BodyTilingMultiplier", "Body Tiling Multiplier", &Settings::BodyTilingMultiplier, settings::Range{ 0.1f, 5.0f } }.Help("Multiplies the detail tiling on skin other than the face.") }
	};
}
