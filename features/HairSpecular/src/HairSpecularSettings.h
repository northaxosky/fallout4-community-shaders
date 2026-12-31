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
			settings::Field{ "HairGlossiness", "Glossiness", &Settings::HairGlossiness, settings::Range{ 0.0f, 100.0f } }.Help("Higher makes hair shinier."),
			settings::Field{ "SpecularMult", "Specular Multiplier", &Settings::SpecularMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "DiffuseMult", "Diffuse Multiplier", &Settings::DiffuseMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "SpecularIndirectMult", "Indirect Specular Multiplier", &Settings::SpecularIndirectMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "DiffuseIndirectMult", "Indirect Diffuse Multiplier", &Settings::DiffuseIndirectMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "BaseColorMult", "Hair Base Color Multiplier", &Settings::BaseColorMult, settings::Range{ 0.0f, 10.0f } },
			settings::Field{ "HairSaturation", "Hair Saturation", &Settings::HairSaturation, settings::Range{ 0.0f, 5.0f } },
			settings::Field{ "Transmission", "Transmission", &Settings::Transmission, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "EnableTangentShift", "Enable Tangent Shift", &Settings::EnableTangentShift }.Help("Varies the shine from strand to strand. The result depends on the hair mod."),
			settings::Field{ "EnableSelfShadow", "Enable Screen-Space Self Shadow", &Settings::EnableSelfShadow }.Help("Hair casts shadows on itself. Without it, hair can look too bright with light behind it."),
			settings::Field{ "SelfShadowStrength", "Self Shadow Strength", &Settings::SelfShadowStrength, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "SelfShadowExponent", "Self Shadow Exponent", &Settings::SelfShadowExponent, settings::Range{ 0.01f, 10.0f } },
			settings::Field{ "SelfShadowScale", "Self Shadow Scale", &Settings::SelfShadowScale, settings::Range{ 0.0f, 10.0f } } }
	};
}
