#pragma once

#include "CreationEngineRaytracing.h"
#include "Settings/SettingsSchema.h"

#include <array>

namespace cs::features::path_tracing
{
	inline constexpr std::array kDenoisers{
		settings::Choice{ "NRD Reblur", cert::Denoiser::kNRDReblur },
		settings::Choice{ "NRD Relax", cert::Denoiser::kNRDRelax },
		settings::Choice{ "DLSS Ray Reconstruction", cert::Denoiser::kDLSSRR },
		settings::Choice{ "Accumulation", cert::Denoiser::kAccumulation },
		settings::Choice{ "None", cert::Denoiser::kNone }
	};

	inline constexpr std::array kRussianRoulette{
		settings::Choice{ "Disabled", cert::RussianRoulette::kDisabled },
		settings::Choice{ "Standard", cert::RussianRoulette::kStandard },
		settings::Choice{ "Enhanced", cert::RussianRoulette::kEnhanced }
	};

	inline constexpr std::array kHairBSDFs{
		settings::Choice{ "None", cert::HairBSDF::kNone },
		settings::Choice{ "Chiang BSDF", cert::HairBSDF::kChiangBSDF },
		settings::Choice{ "Far Field BCSDF", cert::HairBSDF::kFarFieldBCSDF }
	};

	inline constexpr std::array kDiffuseBRDFs{
		settings::Choice{ "Lambert", cert::DiffuseBRDF::kLambert },
		settings::Choice{ "Burley", cert::DiffuseBRDF::kBurley },
		settings::Choice{ "Oren-Nayar", cert::DiffuseBRDF::kOrenNayar },
		settings::Choice{ "Gotanda", cert::DiffuseBRDF::kGotanda },
		settings::Choice{ "Chan", cert::DiffuseBRDF::kChan }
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

	inline constexpr std::array kTimingModes{
		settings::Choice{ "Disabled", cert::TimingMode::kDisabled },
		settings::Choice{ "Standard", cert::TimingMode::kStandard },
		settings::Choice{ "Extended", cert::TimingMode::kExtended }
	};

	// Defaults follow the fo4test integration's FO4 calibration.
	struct Settings
	{
		int Bounces = 5;
		int SamplesPerPixel = 1;
		cert::RussianRoulette RussianRoulette = cert::RussianRoulette::kStandard;
		cert::Denoiser Denoiser = cert::Denoiser::kNRDReblur;

		float Directional = 2.0f;
		float Point = 2.0f;
		float Emissive = 2.0f;
		float Effect = 2.0f;
		float Sky = 2.0f;
		bool LodDimmer = false;

		float RoughnessMin = 0.0f;
		float RoughnessMax = 1.0f;
		float MetalnessMin = 0.0f;
		float MetalnessMax = 1.0f;

		cert::DiffuseBRDF DiffuseBRDF = cert::DiffuseBRDF::kBurley;
		cert::HairBSDF HairBSDF = cert::HairBSDF::kFarFieldBCSDF;
		bool StablePlanes = false;
		bool SubsurfaceScattering = false;
		int SSSSampleCount = 1;
		float SSSMaxSampleRadius = 1.0f;
		bool SSSTransmission = true;
		bool SSSMaterialOverride = false;
		settings::Float3 SSSTransmissionColor{ 1.0f, 0.735f, 0.612f };
		settings::Float3 SSSScatteringColor{ 1.0f, 1.0f, 1.0f };
		float SSSScale = 40.0f;
		float SSSAnisotropy = -0.5f;

		bool HairMaterialOverride = true;
		float HairSmoothness = 0.8f;
		float HairAlbedoMult = 1.0f;
		bool SHaRC = false;
		bool ReSTIRGI = false;
		float TexLODBias = -1.0f;
		float WaterAbsorptionScale = 1.0f;

		cert::PTCullMode PathTracingCull = cert::PTCullMode::kEnabled;
		GodrayMode Godrays = GodrayMode::kShadowed;
		bool DebugMarkers = true;
		cert::TimingMode Timings = cert::TimingMode::kDisabled;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "Bounces", "Bounces", &Settings::Bounces, settings::Range{ 1, 8 } }.Help("Maximum indirect bounces per path."),
			settings::Field{ "SamplesPerPixel", "Samples Per Pixel", &Settings::SamplesPerPixel, settings::Range{ 1, 16 } }.Help("Paths traced per pixel each frame."),
			settings::ChoiceField{ "RussianRoulette", "Russian Roulette", &Settings::RussianRoulette, kRussianRoulette }.Help("Probabilistic early path termination."),
			settings::ChoiceField{ "Denoiser", "Denoiser", &Settings::Denoiser, kDenoisers }.Help("Denoiser applied to the path traced signal. DLSS Ray Reconstruction takes over from DLSS in Upscaling and falls back to NRD Reblur when DLSS is not the upscaler."),
			settings::Field{ "Directional", "Directional Strength", &Settings::Directional, settings::Range{ 0.0f, 20.0f } },
			settings::Field{ "Point", "Point Strength", &Settings::Point, settings::Range{ 0.0f, 20.0f } },
			settings::Field{ "Emissive", "Emissive Strength", &Settings::Emissive, settings::Range{ 0.0f, 20.0f } },
			settings::Field{ "Effect", "Effect Strength", &Settings::Effect, settings::Range{ 0.0f, 20.0f } },
			settings::Field{ "Sky", "Sky Strength", &Settings::Sky, settings::Range{ 0.0f, 20.0f } },
			settings::Field{ "LodDimmer", "LOD Dimmer", &Settings::LodDimmer }.Help("Vanilla behaviour of dimming lights that are far enough."),
			settings::Field{ "RoughnessMin", "Roughness Min", &Settings::RoughnessMin, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "RoughnessMax", "Roughness Max", &Settings::RoughnessMax, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "MetalnessMin", "Metalness Min", &Settings::MetalnessMin, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "MetalnessMax", "Metalness Max", &Settings::MetalnessMax, settings::Range{ 0.0f, 1.0f } },
			settings::ChoiceField{ "DiffuseBRDF", "Diffuse BRDF", &Settings::DiffuseBRDF, kDiffuseBRDFs },
			settings::ChoiceField{ "HairBSDF", "Hair BSDF", &Settings::HairBSDF, kHairBSDFs },
			settings::Field{ "StablePlanes", "Stable Planes", &Settings::StablePlanes }.Help("Separates delta reflection and transmission layers for the denoiser."),
			settings::Field{ "SubsurfaceScattering", "Subsurface Scattering", &Settings::SubsurfaceScattering }.Help("Path traced subsurface scattering on skin."),
			settings::Field{ "SSSSampleCount", "Sample Count", &Settings::SSSSampleCount, settings::Range{ 1, 16 } },
			settings::Field{ "SSSMaxSampleRadius", "Max Sample Radius", &Settings::SSSMaxSampleRadius, settings::Range{ 0.01f, 64.0f } },
			settings::Field{ "SSSTransmission", "Enable Transmission", &Settings::SSSTransmission },
			settings::Field{ "SSSMaterialOverride", "Material Override", &Settings::SSSMaterialOverride }.Help("Replaces the per-material scattering parameters with the values below."),
			settings::Float3Field<Settings>{ "SSSTransmissionColor", "Override Transmission Color", &Settings::SSSTransmissionColor },
			settings::Float3Field<Settings>{ "SSSScatteringColor", "Override Scattering Color", &Settings::SSSScatteringColor },
			settings::Field{ "SSSScale", "Override Scale", &Settings::SSSScale, settings::Range{ 0.01f, 1000.0f } },
			settings::Field{ "SSSAnisotropy", "Override Anisotropy", &Settings::SSSAnisotropy, settings::Range{ -0.99f, 0.99f } },
			settings::Field{ "HairMaterialOverride", "Material Override", &Settings::HairMaterialOverride }.Help("Replaces hair roughness with the smoothness below and scales its albedo."),
			settings::Field{ "HairSmoothness", "Smoothness", &Settings::HairSmoothness, settings::Range{ 0.0f, 1.0f } }.Help("Hair surface smoothness; roughness is 1 - smoothness."),
			settings::Field{ "HairAlbedoMult", "Albedo Multiplier", &Settings::HairAlbedoMult, settings::Range{ 0.0f, 10.0f } }.Help("Scales hair albedo, clamped to 1."),
			settings::Field{ "SHaRC", "SHaRC", &Settings::SHaRC }.Help("Spatially hashed radiance cache for the later bounces."),
			settings::Field{ "ReSTIRGI", "ReSTIR GI", &Settings::ReSTIRGI }.Help("Spatiotemporal resampling of indirect lighting."),
			settings::Field{ "TexLODBias", "Texture LOD Bias", &Settings::TexLODBias, settings::Range{ -4.0f, 4.0f } },
			settings::Field{ "WaterAbsorptionScale", "Water Absorption Scale", &Settings::WaterAbsorptionScale, settings::Range{ 0.01f, 10.0f } },
			settings::ChoiceField{ "PathTracingCull", "Raster Cull", &Settings::PathTracingCull, kCullModes }.Help("Skips raster draws the path tracer replaces."),
			settings::ChoiceField{ "Godrays", "Volumetric Lighting", &Settings::Godrays, kGodrayModes }.Help("Godrays under Raster Cull. Shadowed draws their sun shadows."),
			settings::Field{ "DebugMarkers", "Debug Markers", &Settings::DebugMarkers }.Help("GPU markers for captures."),
			settings::ChoiceField{ "Timings", "Timings", &Settings::Timings, kTimingModes }.Help("CERT pass timings in its log.") }
	};
}
