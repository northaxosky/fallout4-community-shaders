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
		cert::DiffuseBRDF DiffuseBRDF = cert::DiffuseBRDF::kBurley;
		bool StablePlanes = false;
		float TexLODBias = -1.0f;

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
			render::raytracing::ClientFields<Settings>(),
			std::tuple{
				settings::ChoiceField{ "DiffuseBRDF", "Diffuse BRDF", &Settings::DiffuseBRDF, kDiffuseBRDFs },
				settings::Field{ "StablePlanes", "Stable Planes", &Settings::StablePlanes }.Help("Separates delta reflection and transmission layers for the denoiser."),
				settings::Field{ "TexLODBias", "Texture LOD Bias", &Settings::TexLODBias, settings::Range{ -4.0f, 4.0f } },
				settings::Field{ "ReSTIRDI", "ReSTIR DI", &Settings::ReSTIRDI }.Help("Reuses point and spot light samples across pixels and frames on directly visible surfaces."),
				settings::Field{ "ReSTIRDIMaxHistory", "Max History Length", &Settings::ReSTIRDIMaxHistory, settings::Range{ 1, 64 } }.Help("Higher values are smoother but react slower to lighting changes."),
				settings::Field{ "ReSTIRDISpatialSamples", "Spatial Samples", &Settings::ReSTIRDISpatialSamples, settings::Range{ 0, 8 } }.Help("Neighboring pixels reused each frame."),
				settings::Field{ "ReSTIRDISpatialRadius", "Spatial Radius", &Settings::ReSTIRDISpatialRadius, settings::Range{ 1.0f, 64.0f } }.Help("Reuse distance in pixels."),
				settings::Field{ "ReSTIRDIBoilingFilter", "Boiling Filter", &Settings::ReSTIRDIBoilingFilter }.Help("Removes overly bright samples before they spread."),
				settings::Field{ "ReSTIRDIBoilingFilterStrength", "Boiling Filter Strength", &Settings::ReSTIRDIBoilingFilterStrength, settings::Range{ 0.0f, 1.0f } },
				settings::Field{ "ReSTIRDIDiscardInvisible", "Discard Shadowed Samples", &Settings::ReSTIRDIDiscardInvisible }.Help("Less noise in shadows, but darkens around shadow edges."),
				settings::Field{ "ReSTIRGI", "ReSTIR GI", &Settings::ReSTIRGI }.Help("Reuses indirect light samples across pixels and frames."),
				settings::ChoiceField{ "ReSTIRGIResampling", "Resampling", &Settings::ReSTIRGIResampling, kReSTIRGIResamplingModes }.Help("Where samples are reused from. None shades only this frame's own sample, for comparison."),
				settings::ChoiceField{ "ReSTIRGIBiasCorrection", "Bias Correction", &Settings::ReSTIRGIBiasCorrection, kReSTIRGIBiasCorrections }.Help("Ray Traced is the most accurate around corners, but costs extra rays per reused sample."),
				settings::Field{ "ReSTIRGIMaxHistory", "Max History Length", &Settings::ReSTIRGIMaxHistory, settings::Range{ 1, 64 } }.Help("Higher values are smoother but react slower to lighting changes."),
				settings::Field{ "ReSTIRGIMaxAge", "Max Sample Age", &Settings::ReSTIRGIMaxAge, settings::Range{ 1, 255 } }.Help("Frames a sample can be reused for before it is dropped."),
				settings::Field{ "ReSTIRGISpatialSamples", "Spatial Samples", &Settings::ReSTIRGISpatialSamples, settings::Range{ 0, 8 } }.Help("Neighboring pixels reused each frame."),
				settings::Field{ "ReSTIRGISpatialRadius", "Spatial Radius", &Settings::ReSTIRGISpatialRadius, settings::Range{ 1.0f, 64.0f } }.Help("Reuse distance in pixels."),
				settings::Field{ "ReSTIRGIBoilingFilter", "Boiling Filter", &Settings::ReSTIRGIBoilingFilter }.Help("Removes overly bright samples before they spread."),
				settings::Field{ "ReSTIRGIBoilingFilterStrength", "Boiling Filter Strength", &Settings::ReSTIRGIBoilingFilterStrength, settings::Range{ 0.0f, 1.0f } },
				settings::Field{ "ReSTIRGIFinalVisibility", "Final Visibility", &Settings::ReSTIRGIFinalVisibility }.Help("Traces a ray to the selected sample. Without it, light leaks around corners."),
				settings::Field{ "ReSTIRGIFinalMIS", "Final MIS", &Settings::ReSTIRGIFinalMIS }.Help("Blends in this frame's own sample on glossy surfaces, for sharper but noisier reflections."),
				settings::ChoiceField{ "HairBSDF", "Hair BSDF", &Settings::HairBSDF, kHairBSDFs }.Help("Hair Specular sets the glossiness and base color while it is on; otherwise hair keeps its own material values."),
				settings::Field{ "HairAzimuthalRoughness", "Azimuthal Roughness", &Settings::HairAzimuthalRoughness, settings::Range{ 0.05f, 1.0f } }.Help("Highlight width across the strands. Higher values let more locks catch the light; lower values are sharper."),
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
