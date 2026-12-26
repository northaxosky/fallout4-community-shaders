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

		bool SHaRC = false;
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
			ChoiceField<S, cert::RussianRoulette>{ "RussianRoulette", "Russian Roulette", &S::RussianRoulette, kRussianRoulette }.Help("Probabilistic early path termination."),
			ChoiceField<S, cert::Denoiser>{ "Denoiser", "Denoiser", &S::Denoiser, kDenoisers }.Help("Denoiser applied to the traced signal. DLSS Ray Reconstruction takes over from DLSS in Upscaling and falls back to NRD Reblur when DLSS is not the upscaler."),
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

		settings.raytracing.bounces = s.Bounces;
		settings.raytracing.samplesPerPixel = s.SamplesPerPixel;
		settings.raytracing.russianRoulette = s.RussianRoulette;

		settings.lighting.directional = s.Directional;
		settings.lighting.point = s.Point;
		settings.lighting.emissive = s.Emissive;
		settings.lighting.effect = s.Effect;
		settings.lighting.sky = s.Sky;
		settings.lighting.lodDimmer = s.LodDimmer;

		settings.material.roughness = { std::min(s.RoughnessMin, s.RoughnessMax), std::max(s.RoughnessMin, s.RoughnessMax) };
		settings.material.metalness = { std::min(s.MetalnessMin, s.MetalnessMax), std::max(s.MetalnessMin, s.MetalnessMax) };

		settings.sharc.enabled = s.SHaRC;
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
