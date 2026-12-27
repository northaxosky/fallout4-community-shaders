#pragma once

#include "Render/Raytracing/CreationEngineRaytracing.h"
#include "Settings/SettingsSchema.h"

#include <algorithm>
#include <array>
#include <tuple>

// Settings every raytraced feature offers; each one derives from ClientSettings and adds its own.
namespace cs::render::raytracing
{
	inline constexpr std::array kDenoisers{
		settings::Choice{ "None", cert::Denoiser::kNone },
		settings::Choice{ "NRD Reblur", cert::Denoiser::kNRDReblur },
		settings::Choice{ "NRD Relax", cert::Denoiser::kNRDRelax },
		settings::Choice{ "DLSS Ray Reconstruction", cert::Denoiser::kDLSSRR },
		settings::Choice{ "Accumulation", cert::Denoiser::kAccumulation }
	};

	inline constexpr std::array kRussianRoulette{
		settings::Choice{ "Disabled", cert::RussianRoulette::kDisabled },
		settings::Choice{ "Standard", cert::RussianRoulette::kStandard },
		settings::Choice{ "Enhanced", cert::RussianRoulette::kEnhanced }
	};

	inline constexpr std::array kTimingModes{
		settings::Choice{ "Disabled", cert::TimingMode::kDisabled },
		settings::Choice{ "Standard", cert::TimingMode::kStandard },
		settings::Choice{ "Extended", cert::TimingMode::kExtended }
	};

	// Light strengths follow the fo4test integration's FO4 calibration.
	struct ClientSettings
	{
		int Bounces = 2;
		int SamplesPerPixel = 1;
		bool Grass = true;
		cert::RussianRoulette RussianRoulette = cert::RussianRoulette::kStandard;
		cert::Denoiser Denoiser = cert::Denoiser::kNRDReblur;

		// Shared by both NRD denoisers.
		std::uint32_t NRDHistoryFixFrames = 3;
		std::uint32_t NRDHistoryFixStride = 14;
		float NRDFastHistoryClamping = 2.0f;
		float NRDDiffusePrepassBlur = 30.0f;
		float NRDSpecularPrepassBlur = 50.0f;
		float NRDMinHitDistanceWeight = 0.1f;
		float NRDLobeAngleFraction = 0.15f;
		float NRDRoughnessFraction = 0.15f;
		bool NRDAntiFirefly = true;

		std::uint32_t ReblurMaxFrames = 30;
		std::uint32_t ReblurMaxFastFrames = 6;
		std::uint32_t ReblurMaxStabilizedFrames = 30;
		float ReblurMinBlurRadius = 1.0f;
		float ReblurMaxBlurRadius = 30.0f;
		float ReblurPlaneDistance = 0.02f;
		float ReblurFireflySuppressor = 2.0f;
		bool ReblurPrepassMotionOnly = false;

		float RelaxDiffuseSeconds = 0.8f;
		float RelaxSpecularSeconds = 0.8f;
		float RelaxDiffusePhiLuminance = 2.0f;
		float RelaxSpecularPhiLuminance = 1.0f;
		std::uint32_t RelaxAtrousIterations = 5;
		float RelaxSpecularVarianceBoost = 0.0f;
		float RelaxSpecularLobeSlack = 0.15f;
		float RelaxDepthThreshold = 0.003f;
		bool RelaxRoughnessEdgeStopping = true;
		float RelaxLuminanceRelaxation = 0.5f;
		float RelaxNormalRelaxation = 0.3f;
		float RelaxRoughnessRelaxation = 1.0f;
		float RelaxAntilagAcceleration = 0.3f;
		float RelaxAntilagSpatialSigma = 4.5f;
		float RelaxAntilagTemporalSigma = 0.5f;
		float RelaxAntilagReset = 0.5f;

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

		bool SHaRC = false;
		float SHaRCSceneScale = 1.0f;
		int SHaRCAccumFrames = 10;
		int SHaRCStaleFrames = 64;
		float SHaRCRadianceScale = 1000.0f;
		float WaterAbsorptionScale = 1.0f;
		bool ShaderExecutionReordering = true;
		bool UseRayQuery = true;

		cert::TimingMode Timings = cert::TimingMode::kDisabled;
		bool ValidationLayer = false;
	};

	// The shared part of a client's schema; S is the client's own settings type.
	template <class S>
	constexpr auto ClientFields()
	{
		using settings::ChoiceField;
		using settings::Field;
		using settings::Range;
		return std::tuple{
			Field<S, int>{ "Bounces", "Bounces", &S::Bounces, Range{ 1, 8 } }.Help("Maximum indirect bounces per path."),
			Field<S, int>{ "SamplesPerPixel", "Samples Per Pixel", &S::SamplesPerPixel, Range{ 1, 16 } }.Help("Paths traced per pixel each frame."),
			Field<S, bool>{ "Grass", "Grass", &S::Grass }.Help("Includes grass in path tracing."),
			ChoiceField<S, cert::RussianRoulette>{ "RussianRoulette", "Russian Roulette", &S::RussianRoulette, kRussianRoulette }.Help("Probabilistic early path termination."),
			ChoiceField<S, cert::Denoiser>{ "Denoiser", "Denoiser", &S::Denoiser, kDenoisers }.Help("Denoiser applied to the traced signal. DLSS Ray Reconstruction takes over from DLSS in Upscaling and falls back to NRD Reblur when DLSS is not the upscaler."),
			Field<S, std::uint32_t>{ "NRDHistoryFixFrames", "History Fix Frames", &S::NRDHistoryFixFrames, Range{ 0u, 8u } }.Help("Frames rebuilt from neighbors after a history reset. NRD Relax uses 3 at most."),
			Field<S, std::uint32_t>{ "NRDHistoryFixStride", "History Fix Stride", &S::NRDHistoryFixStride, Range{ 1u, 32u } }.Help("Pixels between the neighbors used to rebuild history."),
			Field<S, float>{ "NRDFastHistoryClamping", "Fast History Clamping", &S::NRDFastHistoryClamping, Range{ 1.0f, 3.0f } }.Help("Lower values follow lighting changes faster but are noisier."),
			Field<S, float>{ "NRDDiffusePrepassBlur", "Diffuse Prepass Blur Radius", &S::NRDDiffusePrepassBlur, Range{ 0.0f, 100.0f } }.Help("Blur before accumulation, in pixels."),
			Field<S, float>{ "NRDSpecularPrepassBlur", "Specular Prepass Blur Radius", &S::NRDSpecularPrepassBlur, Range{ 0.0f, 100.0f } }.Help("Blur before accumulation, in pixels."),
			Field<S, float>{ "NRDMinHitDistanceWeight", "Min Hit Distance Weight", &S::NRDMinHitDistanceWeight, Range{ 0.001f, 0.2f } }.Help("Lower values keep more contact shadow detail but are noisier."),
			Field<S, float>{ "NRDLobeAngleFraction", "Lobe Angle Fraction", &S::NRDLobeAngleFraction, Range{ 0.0f, 1.0f } }.Help("Higher values blur across larger normal differences."),
			Field<S, float>{ "NRDRoughnessFraction", "Roughness Fraction", &S::NRDRoughnessFraction, Range{ 0.0f, 1.0f } }.Help("Higher values blur across larger roughness differences."),
			Field<S, bool>{ "NRDAntiFirefly", "Anti Firefly", &S::NRDAntiFirefly }.Help("Suppresses single overly bright pixels."),
			Field<S, std::uint32_t>{ "ReblurMaxFrames", "Max Accumulated Frames", &S::ReblurMaxFrames, Range{ 0u, 63u } }.Help("Higher values are smoother but react slower to lighting changes."),
			Field<S, std::uint32_t>{ "ReblurMaxFastFrames", "Max Fast Accumulated Frames", &S::ReblurMaxFastFrames, Range{ 0u, 63u } }.Help("Length of the short history that keeps the main one responsive."),
			Field<S, std::uint32_t>{ "ReblurMaxStabilizedFrames", "Max Stabilized Frames", &S::ReblurMaxStabilizedFrames, Range{ 0u, 63u } }.Help("Final temporal stabilization. 0 turns it off."),
			Field<S, float>{ "ReblurMinBlurRadius", "Min Blur Radius", &S::ReblurMinBlurRadius, Range{ 0.0f, 30.0f } }.Help("Blur once the history is full, in pixels."),
			Field<S, float>{ "ReblurMaxBlurRadius", "Max Blur Radius", &S::ReblurMaxBlurRadius, Range{ 0.0f, 100.0f } }.Help("Blur while the history is short, in pixels."),
			Field<S, float>{ "ReblurPlaneDistance", "Plane Distance Sensitivity", &S::ReblurPlaneDistance, Range{ 0.0f, 0.2f } }.Help("Higher values blur across larger depth differences."),
			Field<S, float>{ "ReblurFireflySuppressor", "Firefly Suppressor Scale", &S::ReblurFireflySuppressor, Range{ 1.0f, 3.0f } }.Help("Lower values suppress bright outliers more but lose energy."),
			Field<S, bool>{ "ReblurPrepassMotionOnly", "Specular Prepass for Motion Only", &S::ReblurPrepassMotionOnly }.Help("Uses the specular prepass only to track reflections, without blurring them."),
			Field<S, float>{ "RelaxDiffuseSeconds", "Diffuse Accumulation Time", &S::RelaxDiffuseSeconds, Range{ 0.0f, 4.0f } }.Help("Seconds. Higher values are smoother but react slower to lighting changes."),
			Field<S, float>{ "RelaxSpecularSeconds", "Specular Accumulation Time", &S::RelaxSpecularSeconds, Range{ 0.0f, 4.0f } }.Help("Seconds. Higher values are smoother but react slower to lighting changes."),
			Field<S, float>{ "RelaxDiffusePhiLuminance", "Diffuse Luminance Sensitivity", &S::RelaxDiffusePhiLuminance, Range{ 0.0f, 10.0f } }.Help("Higher values blur across larger brightness differences."),
			Field<S, float>{ "RelaxSpecularPhiLuminance", "Specular Luminance Sensitivity", &S::RelaxSpecularPhiLuminance, Range{ 0.0f, 10.0f } }.Help("Higher values blur across larger brightness differences."),
			Field<S, std::uint32_t>{ "RelaxAtrousIterations", "A-Trous Iterations", &S::RelaxAtrousIterations, Range{ 2u, 8u } }.Help("Spatial filter passes. Higher values blur wider and cost more."),
			Field<S, float>{ "RelaxSpecularVarianceBoost", "Specular Variance Boost", &S::RelaxSpecularVarianceBoost, Range{ 0.0f, 8.0f } }.Help("Blurs reflections more where they are hard to track."),
			Field<S, float>{ "RelaxSpecularLobeSlack", "Specular Lobe Angle Slack", &S::RelaxSpecularLobeSlack, Range{ 0.0f, 5.0f } }.Help("Degrees of normal difference reflections always blur across."),
			Field<S, float>{ "RelaxDepthThreshold", "Depth Threshold", &S::RelaxDepthThreshold, Range{ 0.0f, 0.05f } }.Help("Higher values blur across larger depth differences."),
			Field<S, bool>{ "RelaxRoughnessEdgeStopping", "Roughness Edge Stopping", &S::RelaxRoughnessEdgeStopping }.Help("Keeps reflections from blurring across roughness changes."),
			Field<S, float>{ "RelaxLuminanceRelaxation", "Luminance Edge Relaxation", &S::RelaxLuminanceRelaxation, Range{ 0.0f, 1.0f } }.Help("Ignores brightness edges where reflections are hard to track."),
			Field<S, float>{ "RelaxNormalRelaxation", "Normal Edge Relaxation", &S::RelaxNormalRelaxation, Range{ 0.0f, 1.0f } }.Help("Ignores normal edges where reflections are hard to track."),
			Field<S, float>{ "RelaxRoughnessRelaxation", "Roughness Edge Relaxation", &S::RelaxRoughnessRelaxation, Range{ 0.0f, 1.0f } }.Help("Ignores roughness edges depending on roughness and view angle."),
			Field<S, float>{ "RelaxAntilagAcceleration", "Antilag Acceleration", &S::RelaxAntilagAcceleration, Range{ 0.0f, 1.0f } }.Help("How much history is shortened where lighting changes."),
			Field<S, float>{ "RelaxAntilagSpatialSigma", "Antilag Spatial Sigma", &S::RelaxAntilagSpatialSigma, Range{ 0.0f, 10.0f } }.Help("Lower values reset history on smaller lighting changes."),
			Field<S, float>{ "RelaxAntilagTemporalSigma", "Antilag Temporal Sigma", &S::RelaxAntilagTemporalSigma, Range{ 0.0f, 10.0f } }.Help("Lower values reset history on smaller lighting changes."),
			Field<S, float>{ "RelaxAntilagReset", "Antilag Reset Amount", &S::RelaxAntilagReset, Range{ 0.0f, 1.0f } }.Help("How much history is dropped on a reset. 0 never resets."),
			Field<S, float>{ "Directional", "Directional Strength", &S::Directional, Range{ 0.0f, 20.0f } },
			Field<S, float>{ "Point", "Point Strength", &S::Point, Range{ 0.0f, 20.0f } },
			Field<S, float>{ "Emissive", "Emissive Strength", &S::Emissive, Range{ 0.0f, 20.0f } },
			Field<S, float>{ "Effect", "Effect Strength", &S::Effect, Range{ 0.0f, 20.0f } },
			Field<S, float>{ "Sky", "Sky Strength", &S::Sky, Range{ 0.0f, 20.0f } },
			Field<S, bool>{ "LodDimmer", "LOD Dimmer", &S::LodDimmer }.Help("Vanilla behaviour of dimming lights that are far enough."),
			Field<S, float>{ "RoughnessMin", "Roughness Min", &S::RoughnessMin, Range{ 0.0f, 1.0f } },
			Field<S, float>{ "RoughnessMax", "Roughness Max", &S::RoughnessMax, Range{ 0.0f, 1.0f } },
			Field<S, float>{ "MetalnessMin", "Metalness Min", &S::MetalnessMin, Range{ 0.0f, 1.0f } },
			Field<S, float>{ "MetalnessMax", "Metalness Max", &S::MetalnessMax, Range{ 0.0f, 1.0f } },
			Field<S, bool>{ "SHaRC", "SHaRC", &S::SHaRC }.Help("Spatially hashed radiance cache for the later bounces."),
			Field<S, float>{ "SHaRCSceneScale", "Scene Scale", &S::SHaRCSceneScale, Range{ 0.1f, 10.0f } }.Help("Higher values use smaller cache cells: more detail, but noisier."),
			Field<S, int>{ "SHaRCAccumFrames", "Accumulated Frames", &S::SHaRCAccumFrames, Range{ 1, 128 } }.Help("Higher values are smoother but react slower to lighting changes."),
			Field<S, int>{ "SHaRCStaleFrames", "Stale Frames", &S::SHaRCStaleFrames, Range{ 8, 1024 } }.Help("Frames an unused cache cell is kept."),
			Field<S, float>{ "SHaRCRadianceScale", "Radiance Scale", &S::SHaRCRadianceScale, Range{ 1.0f, 10000.0f } }.Help("Precision of the cached light. Lower values allow brighter light but lose dim detail."),
			Field<S, float>{ "WaterAbsorptionScale", "Water Absorption Scale", &S::WaterAbsorptionScale, Range{ 0.01f, 10.0f } },
			Field<S, bool>{ "ShaderExecutionReordering", "Shader Execution Reordering", &S::ShaderExecutionReordering }.Help("Groups similar rays for speed, on GPUs that support it."),
			Field<S, bool>{ "UseRayQuery", "Use Ray Query", &S::UseRayQuery, {}, settings::ApplyTiming::kNextLaunch }.Help("Traces from compute shaders. Ignored while Shader Execution Reordering is active. Needs a restart."),
			ChoiceField<S, cert::TimingMode>{ "Timings", "Timings", &S::Timings, kTimingModes }.Help("CERT pass timings in its log."),
			Field<S, bool>{ "ValidationLayer", "Validation Layer", &S::ValidationLayer, {}, settings::ApplyTiming::kNextLaunch }.Help("Checks CERT's rendering calls for errors, slow. Needs a restart.")
		};
	}

	[[nodiscard]] inline cert::Settings ToCert(const ClientSettings& a_settings)
	{
		const auto& s = a_settings;

		cert::Settings settings{};
		settings.general.denoiser = s.Denoiser;

		settings.nrd.historyFixFrameNum = s.NRDHistoryFixFrames;
		settings.nrd.historyFixBasePixelStride = s.NRDHistoryFixStride;
		settings.nrd.fastHistoryClampingSigmaScale = s.NRDFastHistoryClamping;
		settings.nrd.diffusePrepassBlurRadius = s.NRDDiffusePrepassBlur;
		settings.nrd.specularPrepassBlurRadius = s.NRDSpecularPrepassBlur;
		settings.nrd.minHitDistanceWeight = s.NRDMinHitDistanceWeight;
		settings.nrd.lobeAngleFraction = s.NRDLobeAngleFraction;
		settings.nrd.roughnessFraction = s.NRDRoughnessFraction;
		settings.nrd.enableAntiFirefly = s.NRDAntiFirefly;

		settings.nrdReblur.maxAccumulatedFrameNum = s.ReblurMaxFrames;
		settings.nrdReblur.maxFastAccumulatedFrameNum = s.ReblurMaxFastFrames;
		settings.nrdReblur.maxStabilizedFrameNum = s.ReblurMaxStabilizedFrames;
		settings.nrdReblur.minBlurRadius = s.ReblurMinBlurRadius;
		settings.nrdReblur.maxBlurRadius = s.ReblurMaxBlurRadius;
		settings.nrdReblur.planeDistanceSensitivity = s.ReblurPlaneDistance;
		settings.nrdReblur.fireflySuppressorMinRelativeScale = s.ReblurFireflySuppressor;
		settings.nrdReblur.usePrepassOnlyForSpecularMotionEstimation = s.ReblurPrepassMotionOnly;

		settings.nrdRelax.diffuseAccumulationSeconds = s.RelaxDiffuseSeconds;
		settings.nrdRelax.specularAccumulationSeconds = s.RelaxSpecularSeconds;
		settings.nrdRelax.diffusePhiLuminance = s.RelaxDiffusePhiLuminance;
		settings.nrdRelax.specularPhiLuminance = s.RelaxSpecularPhiLuminance;
		settings.nrdRelax.atrousIterationNum = s.RelaxAtrousIterations;
		settings.nrdRelax.specularVarianceBoost = s.RelaxSpecularVarianceBoost;
		settings.nrdRelax.specularLobeAngleSlack = s.RelaxSpecularLobeSlack;
		settings.nrdRelax.depthThreshold = s.RelaxDepthThreshold;
		settings.nrdRelax.enableRoughnessEdgeStopping = s.RelaxRoughnessEdgeStopping;
		settings.nrdRelax.luminanceEdgeStoppingRelaxation = s.RelaxLuminanceRelaxation;
		settings.nrdRelax.normalEdgeStoppingRelaxation = s.RelaxNormalRelaxation;
		settings.nrdRelax.roughnessEdgeStoppingRelaxation = s.RelaxRoughnessRelaxation;
		settings.nrdRelax.antilagAccelerationAmount = s.RelaxAntilagAcceleration;
		settings.nrdRelax.antilagSpatialSigmaScale = s.RelaxAntilagSpatialSigma;
		settings.nrdRelax.antilagTemporalSigmaScale = s.RelaxAntilagTemporalSigma;
		settings.nrdRelax.antilagResetAmount = s.RelaxAntilagReset;

		settings.raytracing.bounces = s.Bounces;
		settings.raytracing.samplesPerPixel = s.SamplesPerPixel;
		settings.raytracing.russianRoulette = s.RussianRoulette;
		settings.experimental.renderGrass = s.Grass;

		settings.lighting.directional = s.Directional;
		settings.lighting.point = s.Point;
		settings.lighting.emissive = s.Emissive;
		settings.lighting.effect = s.Effect;
		settings.lighting.sky = s.Sky;
		settings.lighting.lodDimmer = s.LodDimmer;

		settings.material.roughness = { std::min(s.RoughnessMin, s.RoughnessMax), std::max(s.RoughnessMin, s.RoughnessMax) };
		settings.material.metalness = { std::min(s.MetalnessMin, s.MetalnessMax), std::max(s.MetalnessMin, s.MetalnessMax) };

		settings.sharc.enabled = s.SHaRC;
		settings.sharc.sceneScale = s.SHaRCSceneScale;
		settings.sharc.accumFrameNum = s.SHaRCAccumFrames;
		settings.sharc.staleFrameNum = s.SHaRCStaleFrames;
		settings.sharc.radianceScale = s.SHaRCRadianceScale;
		settings.water.absorptionScale = s.WaterAbsorptionScale;
		settings.advanced.shaderExecutionReordering = s.ShaderExecutionReordering;
		settings.debug.timings = s.Timings;
		return settings;
	}

	[[nodiscard]] inline cert::RendererSettings ToCertRenderer(const ClientSettings& a_settings)
	{
		return { .useRayQuery = a_settings.UseRayQuery, .validationLayer = a_settings.ValidationLayer };
	}
}
