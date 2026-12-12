#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::hair_specular
{
	struct Settings
	{
		float HairGlossiness = 70.0f;
		float SpecularMult = 1.0f;
		float DiffuseMult = 1.0f;
		float SpecularIndirectMult = 1.0f;
		float DiffuseIndirectMult = 1.0f;
		float BaseColorMult = 1.5f;
		float HairSaturation = 1.0f;
		float Transmission = 1.0f;
		bool EnableTangentShift = true;
		bool EnableSelfShadow = true;
		float SelfShadowStrength = 1.0f;
		float SelfShadowExponent = 0.1f;
		float SelfShadowScale = 2.5f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "HairGlossiness", "Glossiness", &Settings::HairGlossiness, settings::Range{ 0.0f, 100.0f } }.Help("Controls the glossiness of the hair. It sets the roughness of the hair surface."),
			settings::Field{ "SpecularMult", "Specular Multiplier", &Settings::SpecularMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "DiffuseMult", "Diffuse Multiplier", &Settings::DiffuseMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "SpecularIndirectMult", "Indirect Specular Multiplier", &Settings::SpecularIndirectMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "DiffuseIndirectMult", "Indirect Diffuse Multiplier", &Settings::DiffuseIndirectMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "BaseColorMult", "Hair Base Color Multiplier", &Settings::BaseColorMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "HairSaturation", "Hair Saturation", &Settings::HairSaturation, settings::Range{ 0.0f, 5.0f } },
			settings::Field{ "Transmission", "Transmission", &Settings::Transmission, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "EnableTangentShift", "Enable Tangent Shift", &Settings::EnableTangentShift }.Help("Enables the use of a tangent shift texture to vary specular highlights across hair strands. Result may vary based on the hair model used."),
			settings::Field{ "EnableSelfShadow", "Enable Screen-Space Self Shadow", &Settings::EnableSelfShadow }.Help("Enables screen-space self-shadowing for hair. The Marschner hair model might have overly bright transmission without self-shadowing."),
			settings::Field{ "SelfShadowStrength", "Self Shadow Strength", &Settings::SelfShadowStrength, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "SelfShadowExponent", "Self Shadow Exponent", &Settings::SelfShadowExponent, settings::Range{ 0.01f, 10.0f } },
			settings::Field{ "SelfShadowScale", "Self Shadow Scale", &Settings::SelfShadowScale, settings::Range{ 0.0f, 10.0f } } }
	};
}
