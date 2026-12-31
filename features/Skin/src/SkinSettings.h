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
		float PhysicalMainRoughnessMultiplier = 1.3f;
		float PhysicalSecondRoughnessMultiplier = 0.75f;
		float PhysicalSpecularStrength = 1.0f;
		bool TransmissionEnabled = true;
		float Transmission = 0.1f;
		float TransmissionDepth = 0.2f;
		float SSSAmount = 1.0f;
		float WetResponse = 1.0f;
		float Fuzz = 1.0f;
		float FuzzRoughness = 0.35f;
		float FuzzF0 = 0.045f;
		bool DetailEnabled = true;
		float DetailStrength = 0.25f;
		float DetailTiling = 10.0f;
		float BodyTilingMultiplier = 2.0f;
		float ExtraSkinWetness = 0.0f;
		float WetFadeTime = 10.0f;
		float StartSweat = 0.75f;
		float FullSweat = 0.15f;
		// Noise scale, lacunarity and persistence, then the normal scale.
		settings::Color4 WetParams{ 512.0f, 0.7f, 10.0f, 4.0f };
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "Roughness", "Primary Roughness", &Settings::Roughness, settings::Range{ 0.0f, 1.0f } }.Help("How rough the skin's wide shine is. The skin's gloss map changes it too."),
			settings::Field{ "SecondaryRoughness", "Secondary Roughness", &Settings::SecondaryRoughness, settings::Range{ 0.0f, 1.0f } }.Help("How rough the small, oily shine is. Lower is sharper."),
			settings::Field{ "SpecularTextureMultiplier", "Specular Texture Multiplier", &Settings::SpecularTextureMultiplier, settings::Range{ 0.0f, 10.0f } }.Help("How much the skin's gloss map matters."),
			settings::Field{ "SecondarySpecularStrength", "Secondary Specular Strength", &Settings::SecondarySpecularStrength, settings::Range{ 0.0f, 1.0f } }.Help("How much oily shine there is."),
			settings::Field{ "Reflectance", "Reflectance (F0)", &Settings::Reflectance, settings::Range{ 0.0f, 0.1f } },
			settings::Field{ "ExtraEdgeRoughness", "Extra Edge Roughness", &Settings::ExtraEdgeRoughness, settings::Range{ 0.0f, 1.0f } }.Help("Softens the shine toward the edges of the face and body."),
			settings::Field{ "BaseColorMultiplier", "Base Color Multiplier", &Settings::BaseColorMultiplier, settings::Range{ 0.0f, 2.0f } },
			settings::Field{ "PhysicalMainRoughnessMultiplier", "Physical Main Roughness Multiplier", &Settings::PhysicalMainRoughnessMultiplier, settings::Range{ 0.0f, 2.0f } }.Help("Changes the wide shine of skin with a controls texture."),
			settings::Field{ "PhysicalSecondRoughnessMultiplier", "Physical Second Roughness Multiplier", &Settings::PhysicalSecondRoughnessMultiplier, settings::Range{ 0.0f, 2.0f } }.Help("Changes the oily shine of skin with a controls texture."),
			settings::Field{ "PhysicalSpecularStrength", "Physical Specular Multiplier", &Settings::PhysicalSpecularStrength, settings::Range{ 0.0f, 2.0f } }.Help("Changes how much skin with a controls texture reflects."),
			settings::Field{ "TransmissionEnabled", "Enable Transmission", &Settings::TransmissionEnabled }.Help("Lets light through thin skin, such as ears. Needs a material file with a thickness texture."),
			settings::Field{ "Transmission", "Transmission Strength", &Settings::Transmission, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "TransmissionDepth", "Transmission Attenuation Scale", &Settings::TransmissionDepth, settings::Range{ 0.0f, 1.0f } }.Help("How deep light passes through skin."),
			settings::Field{ "SSSAmount", "Post-process SSS Strength", &Settings::SSSAmount, settings::Range{ 0.0f, 1.0f } }.Help("How much Subsurface Scattering softens skin."),
			settings::Field{ "WetResponse", "Wetness Response", &Settings::WetResponse, settings::Range{ 0.0f, 1.0f } }.Help("How wet skin looks from Wetness Effects."),
			settings::Field{ "Fuzz", "Fuzz Strength", &Settings::Fuzz, settings::Range{ 0.0f, 2.0f } }.Help("Soft light at the edges, like fine hair on skin."),
			settings::Field{ "FuzzRoughness", "Fuzz Roughness", &Settings::FuzzRoughness, settings::Range{ 0.1f, 1.0f } },
			settings::Field{ "FuzzF0", "Fuzz F0", &Settings::FuzzF0, settings::Range{ 0.0f, 0.5f } },
			settings::Field{ "DetailEnabled", "Allow Detail", &Settings::DetailEnabled }.Help("Adds pores."),
			settings::Field{ "DetailStrength", "Detail Strength", &Settings::DetailStrength, settings::Range{ -2.0f, 2.0f } },
			settings::Field{ "DetailTiling", "Detail Tiling", &Settings::DetailTiling, settings::Range{ 0.1f, 100.0f } },
			settings::Field{ "BodyTilingMultiplier", "Body Tiling Multiplier", &Settings::BodyTilingMultiplier, settings::Range{ 0.1f, 5.0f } }.Help("Size of the pores on the body. Higher makes them smaller."),
			settings::Field{ "ExtraSkinWetness", "Extra skin wetness", &Settings::ExtraSkinWetness, settings::Range{ 0.0f, 2.0f } }.Help("Keeps all skin and hair wet. Needs Wetness Effects."),
			settings::Field{ "WetFadeTime", "Wetness fade time", &Settings::WetFadeTime, settings::Range{ 0.0f, 50.0f } }.Help("How long sweat takes to dry. Water takes twice as long."),
			settings::Field{ "StartSweat", "Sweat starts below action points", &Settings::StartSweat, settings::Range{ 0.0f, 1.0f } }.Help("Characters start to sweat below this share of action points."),
			settings::Field{ "FullSweat", "Full sweat below action points", &Settings::FullSweat, settings::Range{ 0.0f, 1.0f } }.Help("Characters are covered in sweat below this share of action points."),
			settings::ColorField<Settings>{ "WetParams", "Droplet noise scale, lacunarity and persistence, and normal scale.", &Settings::WetParams } }
	};
}
