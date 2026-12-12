#pragma once

#include "Render/Raytracing/ClientSettings.h"

#include <array>

namespace cs::features::path_tracing
{
	namespace cert = render::cert;

	inline constexpr std::array kDiffuseBRDFs{
		settings::Choice{ "Lambert", cert::DiffuseBRDF::kLambert },
		settings::Choice{ "Burley", cert::DiffuseBRDF::kBurley },
		settings::Choice{ "Oren-Nayar", cert::DiffuseBRDF::kOrenNayar },
		settings::Choice{ "Gotanda", cert::DiffuseBRDF::kGotanda },
		settings::Choice{ "Chan", cert::DiffuseBRDF::kChan }
	};

	inline constexpr std::array kHairBSDFs{
		settings::Choice{ "None", cert::HairBSDF::kNone },
		settings::Choice{ "Chiang BSDF", cert::HairBSDF::kChiangBSDF },
		settings::Choice{ "Far Field BCSDF", cert::HairBSDF::kFarFieldBCSDF }
	};

	inline constexpr std::array kCullModes{
		settings::Choice{ "Disabled", cert::PTCullMode::kDisabled },
		settings::Choice{ "Enabled", cert::PTCullMode::kEnabled },
		settings::Choice{ "Full", cert::PTCullMode::kFull }
	};

	// Volumetric lighting while the raster cull is on; the cull would otherwise empty its shadow cascades.
	enum class GodrayMode : std::uint32_t
	{
		kDisabled = 0,
		kUnshadowed = 1,  // Shadow cascades stay culled, shafts are not occluded by the sun shadows
		kShadowed = 2     // CERT keeps drawing the cascades volumetric lighting samples
	};

	inline constexpr std::array kGodrayModes{
		settings::Choice{ "Disabled", GodrayMode::kDisabled },
		settings::Choice{ "Unshadowed", GodrayMode::kUnshadowed },
		settings::Choice{ "Shadowed", GodrayMode::kShadowed }
	};

	struct Settings : render::raytracing::ClientSettings
	{
		cert::DiffuseBRDF DiffuseBRDF = cert::DiffuseBRDF::kBurley;
		bool StablePlanes = false;
		float TexLODBias = -1.0f;

		cert::HairBSDF HairBSDF = cert::HairBSDF::kFarFieldBCSDF;
		bool HairMaterialOverride = true;
		float HairSmoothness = 0.8f;
		float HairAlbedoMult = 1.0f;

		bool SubsurfaceScattering = false;
		int SSSSampleCount = 1;
		float SSSMaxSampleRadius = 1.0f;
		bool SSSTransmission = true;
		bool SSSMaterialOverride = false;
		settings::Float3 SSSTransmissionColor{ 1.0f, 0.735f, 0.612f };
		settings::Float3 SSSScatteringColor{ 1.0f, 1.0f, 1.0f };
		float SSSScale = 40.0f;
		float SSSAnisotropy = -0.5f;

		cert::PTCullMode PathTracingCull = cert::PTCullMode::kEnabled;
		GodrayMode Godrays = GodrayMode::kShadowed;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple_cat(
			render::raytracing::ClientFields<Settings>(),
			std::tuple{
				settings::ChoiceField{ "DiffuseBRDF", "Diffuse BRDF", &Settings::DiffuseBRDF, kDiffuseBRDFs },
				settings::Field{ "StablePlanes", "Stable Planes", &Settings::StablePlanes }.Help("Separates delta reflection and transmission layers for the denoiser."),
				settings::Field{ "TexLODBias", "Texture LOD Bias", &Settings::TexLODBias, settings::Range{ -4.0f, 4.0f } },
				settings::ChoiceField{ "HairBSDF", "Hair BSDF", &Settings::HairBSDF, kHairBSDFs },
				settings::Field{ "HairMaterialOverride", "Material Override", &Settings::HairMaterialOverride }.Help("Replaces hair roughness with the smoothness below and scales its albedo."),
				settings::Field{ "HairSmoothness", "Smoothness", &Settings::HairSmoothness, settings::Range{ 0.0f, 1.0f } }.Help("Hair surface smoothness; roughness is 1 - smoothness."),
				settings::Field{ "HairAlbedoMult", "Albedo Multiplier", &Settings::HairAlbedoMult, settings::Range{ 0.0f, 10.0f } }.Help("Scales hair albedo, clamped to 1."),
				settings::Field{ "SubsurfaceScattering", "Subsurface Scattering", &Settings::SubsurfaceScattering }.Help("Traced subsurface scattering on skin."),
				settings::Field{ "SSSSampleCount", "Sample Count", &Settings::SSSSampleCount, settings::Range{ 1, 16 } },
				settings::Field{ "SSSMaxSampleRadius", "Max Sample Radius", &Settings::SSSMaxSampleRadius, settings::Range{ 0.01f, 64.0f } },
				settings::Field{ "SSSTransmission", "Enable Transmission", &Settings::SSSTransmission },
				settings::Field{ "SSSMaterialOverride", "Material Override", &Settings::SSSMaterialOverride }.Help("Replaces the per-material scattering parameters with the values below."),
				settings::Float3Field<Settings>{ "SSSTransmissionColor", "Override Transmission Color", &Settings::SSSTransmissionColor },
				settings::Float3Field<Settings>{ "SSSScatteringColor", "Override Scattering Color", &Settings::SSSScatteringColor },
				settings::Field{ "SSSScale", "Override Scale", &Settings::SSSScale, settings::Range{ 0.01f, 1000.0f } },
				settings::Field{ "SSSAnisotropy", "Override Anisotropy", &Settings::SSSAnisotropy, settings::Range{ -0.99f, 0.99f } },
				settings::ChoiceField{ "PathTracingCull", "Raster Cull", &Settings::PathTracingCull, kCullModes }.Help("Skips raster draws the path tracer replaces."),
				settings::ChoiceField{ "Godrays", "Volumetric Lighting", &Settings::Godrays, kGodrayModes }.Help("Godrays under Raster Cull. Shadowed draws their sun shadows.") })
	};
}
