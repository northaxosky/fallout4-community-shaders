#pragma once

#include "Render/Raytracing/ClientSettings.h"

#include <array>

namespace cs::features::path_tracing
{
	namespace cert = render::cert;

	inline constexpr auto kDenoisers = std::apply([](auto... a_shared) {
		return std::array{ a_shared..., settings::Choice{ "Accumulation", cert::Denoiser::kAccumulation } };
	},
		render::raytracing::kDenoisers);

	inline constexpr std::array kDiffuseBRDFs{
		settings::Choice{ "Lambert", cert::DiffuseBRDF::kLambert },
		settings::Choice{ "Burley", cert::DiffuseBRDF::kBurley },
		settings::Choice{ "Oren-Nayar", cert::DiffuseBRDF::kOrenNayar },
		settings::Choice{ "Gotanda", cert::DiffuseBRDF::kGotanda },
		settings::Choice{ "Chan", cert::DiffuseBRDF::kChan }
	};

	inline constexpr std::array kReSTIRGIResamplingModes{
		settings::Choice{ "None", cert::ReSTIRGIResamplingMode::kNone },
		settings::Choice{ "Temporal", cert::ReSTIRGIResamplingMode::kTemporal },
		settings::Choice{ "Spatial", cert::ReSTIRGIResamplingMode::kSpatial },
		settings::Choice{ "Temporal and Spatial", cert::ReSTIRGIResamplingMode::kTemporalAndSpatial },
		settings::Choice{ "Fused Spatiotemporal", cert::ReSTIRGIResamplingMode::kFusedSpatiotemporal }
	};

	inline constexpr std::array kReSTIRGIBiasCorrections{
		settings::Choice{ "Off", cert::ReSTIRGIBiasCorrection::kOff },
		settings::Choice{ "Basic", cert::ReSTIRGIBiasCorrection::kBasic },
		settings::Choice{ "Ray Traced", cert::ReSTIRGIBiasCorrection::kRaytraced }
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
		static constexpr auto kMode = cert::Mode::kPathTracing;
		float WaterAbsorptionScale = 1.0f;
		cert::DiffuseBRDF DiffuseBRDF = cert::DiffuseBRDF::kBurley;
		bool StablePlanes = false;

		bool ReSTIRDI = false;
		int ReSTIRDIMaxHistory = 20;
		int ReSTIRDISpatialSamples = 2;
		float ReSTIRDISpatialRadius = 32.0f;
		bool ReSTIRDIBoilingFilter = true;
		float ReSTIRDIBoilingFilterStrength = 0.2f;
		bool ReSTIRDIDiscardInvisible = false;

		bool ReSTIRGI = false;
		cert::ReSTIRGIResamplingMode ReSTIRGIResampling = cert::ReSTIRGIResamplingMode::kTemporalAndSpatial;
		cert::ReSTIRGIBiasCorrection ReSTIRGIBiasCorrection = cert::ReSTIRGIBiasCorrection::kBasic;
		int ReSTIRGIMaxHistory = 20;
		int ReSTIRGIMaxAge = 100;
		int ReSTIRGISpatialSamples = 2;
		float ReSTIRGISpatialRadius = 32.0f;
		bool ReSTIRGIBoilingFilter = true;
		float ReSTIRGIBoilingFilterStrength = 0.4f;
		bool ReSTIRGIFinalVisibility = true;
		bool ReSTIRGIFinalMIS = false;

		cert::HairBSDF HairBSDF = cert::HairBSDF::kFarFieldBCSDF;
		float HairAzimuthalRoughness = 0.5f;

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
			render::raytracing::ClientFields<Settings>(kDenoisers),
			std::tuple{
				settings::Field{ "WaterAbsorptionScale", "Water Absorption Scale", &Settings::WaterAbsorptionScale, settings::Range{ 0.01f, 10.0f } },
				settings::ChoiceField{ "DiffuseBRDF", "Diffuse BRDF", &Settings::DiffuseBRDF, kDiffuseBRDFs },
				settings::Field{ "StablePlanes", "Stable Planes", &Settings::StablePlanes }.Help("Handles mirror reflections and glass separately, so they stay sharper."),
				settings::Field{ "ReSTIRDI", "ReSTIR DI", &Settings::ReSTIRDI }.Help("Less noise from lamps, by reusing light samples from nearby pixels and past frames."),
				settings::Field{ "ReSTIRDIMaxHistory", "Max History Length", &Settings::ReSTIRDIMaxHistory, settings::Range{ 1, 64 } }.Help("Higher is smoother but slower to react to light changes."),
				settings::Field{ "ReSTIRDISpatialSamples", "Spatial Samples", &Settings::ReSTIRDISpatialSamples, settings::Range{ 0, 8 } }.Help("Neighboring pixels reused each frame."),
				settings::Field{ "ReSTIRDISpatialRadius", "Spatial Radius", &Settings::ReSTIRDISpatialRadius, settings::Range{ 1.0f, 64.0f } }.Help("Reuse distance in pixels."),
				settings::Field{ "ReSTIRDIBoilingFilter", "Boiling Filter", &Settings::ReSTIRDIBoilingFilter }.Help("Removes single, overly bright spots before they spread."),
				settings::Field{ "ReSTIRDIBoilingFilterStrength", "Boiling Filter Strength", &Settings::ReSTIRDIBoilingFilterStrength, settings::Range{ 0.0f, 1.0f } },
				settings::Field{ "ReSTIRDIDiscardInvisible", "Discard Shadowed Samples", &Settings::ReSTIRDIDiscardInvisible }.Help("Less noise in shadows, but darkens around shadow edges."),
				settings::Field{ "ReSTIRGI", "ReSTIR GI", &Settings::ReSTIRGI }.Help("Less noise in bounced light, by reusing samples from nearby pixels and past frames."),
				settings::ChoiceField{ "ReSTIRGIResampling", "Resampling", &Settings::ReSTIRGIResampling, kReSTIRGIResamplingModes }.Help("Where samples are reused from. None is only for comparing."),
				settings::ChoiceField{ "ReSTIRGIBiasCorrection", "Bias Correction", &Settings::ReSTIRGIBiasCorrection, kReSTIRGIBiasCorrections }.Help("Ray Traced looks best around corners but costs the most."),
				settings::Field{ "ReSTIRGIMaxHistory", "Max History Length", &Settings::ReSTIRGIMaxHistory, settings::Range{ 1, 64 } }.Help("Higher is smoother but slower to react to light changes."),
				settings::Field{ "ReSTIRGIMaxAge", "Max Sample Age", &Settings::ReSTIRGIMaxAge, settings::Range{ 1, 255 } }.Help("How many frames a sample can be reused."),
				settings::Field{ "ReSTIRGISpatialSamples", "Spatial Samples", &Settings::ReSTIRGISpatialSamples, settings::Range{ 0, 8 } }.Help("Neighboring pixels reused each frame."),
				settings::Field{ "ReSTIRGISpatialRadius", "Spatial Radius", &Settings::ReSTIRGISpatialRadius, settings::Range{ 1.0f, 64.0f } }.Help("Reuse distance in pixels."),
				settings::Field{ "ReSTIRGIBoilingFilter", "Boiling Filter", &Settings::ReSTIRGIBoilingFilter }.Help("Removes single, overly bright spots before they spread."),
				settings::Field{ "ReSTIRGIBoilingFilterStrength", "Boiling Filter Strength", &Settings::ReSTIRGIBoilingFilterStrength, settings::Range{ 0.0f, 1.0f } },
				settings::Field{ "ReSTIRGIFinalVisibility", "Final Visibility", &Settings::ReSTIRGIFinalVisibility }.Help("Stops light from leaking around corners. Costs one more ray."),
				settings::Field{ "ReSTIRGIFinalMIS", "Final MIS", &Settings::ReSTIRGIFinalMIS }.Help("Sharper reflections on glossy surfaces, with more noise."),
				settings::ChoiceField{ "HairBSDF", "Hair BSDF", &Settings::HairBSDF, kHairBSDFs }.Help("How hair reflects light. While Hair Specular is on, its glossiness and color are used."),
				settings::Field{ "HairAzimuthalRoughness", "Azimuthal Roughness", &Settings::HairAzimuthalRoughness, settings::Range{ 0.05f, 1.0f } }.Help("How wide the shine on hair is. Lower is sharper."),
				settings::Field{ "SubsurfaceScattering", "Subsurface Scattering", &Settings::SubsurfaceScattering }.Help("Light shines softly through skin."),
				settings::Field{ "SSSSampleCount", "Sample Count", &Settings::SSSSampleCount, settings::Range{ 1, 16 } },
				settings::Field{ "SSSMaxSampleRadius", "Max Sample Radius", &Settings::SSSMaxSampleRadius, settings::Range{ 0.01f, 64.0f } },
				settings::Field{ "SSSTransmission", "Enable Transmission", &Settings::SSSTransmission },
				settings::Field{ "SSSMaterialOverride", "Material Override", &Settings::SSSMaterialOverride }.Help("Uses the values below for every material."),
				settings::Float3Field<Settings>{ "SSSTransmissionColor", "Override Transmission Color", &Settings::SSSTransmissionColor },
				settings::Float3Field<Settings>{ "SSSScatteringColor", "Override Scattering Color", &Settings::SSSScatteringColor },
				settings::Field{ "SSSScale", "Override Scale", &Settings::SSSScale, settings::Range{ 0.01f, 1000.0f } },
				settings::Field{ "SSSAnisotropy", "Override Anisotropy", &Settings::SSSAnisotropy, settings::Range{ -0.99f, 0.99f } },
				settings::ChoiceField{ "PathTracingCull", "Raster Cull", &Settings::PathTracingCull, kCullModes }.Help("Skips drawing what path tracing replaces. Faster."),
				settings::ChoiceField{ "Godrays", "Volumetric Lighting", &Settings::Godrays, kGodrayModes }.Help("Light shafts while Raster Cull is on. Shadowed also draws the sun shadows they need.") })
	};
}
