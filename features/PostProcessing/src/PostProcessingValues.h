#pragma once

#include "GradingSettings.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>

namespace cs::features::post_processing
{
	inline constexpr unsigned kLocalExposureBlurMip = 5;

	constexpr unsigned LocalExposureMip(unsigned width, unsigned height)
	{
		// Skyrim halves both axes, rounding up, and stops when either reaches one.
		const unsigned shorter = (std::min)(width, height);
		if (shorter < 2)
			return 0;
		const unsigned levels = std::bit_width(shorter - 1);
		// An odd square can require one more level than D3D11 permits.
		const unsigned last = std::bit_width((std::max)(width, height)) - 1;
		return (std::min)({ kLocalExposureBlurMip, levels, last });
	}

	// Each setup thread reads a clamped 2x2 block. Include the last row and
	// column on odd targets, otherwise fully defocused highlights there vanish.
	constexpr unsigned DoFHalfSize(unsigned size) noexcept
	{
		return (std::max)(1u, (size + 1) / 2);
	}

	struct CameraOptics
	{
		float focalLengthMM, horizontalFov, vignetteRatio;
		float fNumber;
		unsigned blades;
		float rotationDegrees;
		float sensorWidthMM;
	};

	// Only restore a value we still own. A later zoom or console change takes precedence.
	struct WorldFov
	{
		float previous{}, applied{};

		static constexpr float tolerance = .01f;
		static const char* Status(float requested, float written, float world) noexcept
		{
			if (requested <= 0)
				return "Inactive";
			if (world <= 0 || !std::isfinite(world))
				return "Unavailable";
			if (std::abs(requested - written) >= tolerance)
				return "Pending";
			return std::abs(world - written) < tolerance ? "Applied" : "Overridden";
		}

		void Set(float& world, float requested) noexcept
		{
			const bool owned = applied > 0 && std::abs(world - applied) < tolerance;
			if (requested == 0) {
				if (owned)
					world = previous;
				applied = 0;
			} else if (std::abs(requested - applied) >= tolerance) {
				if (!owned)
					previous = world;
				world = applied = requested;
			}
		}
	};

	// Releasing a cached scene view does not discard the adaptation buffer.
	struct SceneHistory
	{
		enum class MeterStep
		{
			Off,
			Reset,
			Advance,
			Reuse
		};

		struct Inputs
		{
			// Compare identities only within a frame. Never retain the engine SRV.
			std::uintptr_t view;
			unsigned target;
			bool local, bloom, motion, focus, lens, glare, flare;
			bool operator==(const Inputs&) const = default;
		};

		std::optional<unsigned> rendered, measured, advanced;
		Inputs inputs{};

		// A transient input loss invalidates the views. Never meter the same
		// frame twice, or feed a second time step to the optical effects.
		void Invalidate(unsigned frame, bool meter) noexcept
		{
			rendered.reset();
			if (!meter || measured != frame)
				measured.reset();
		}

		float Delta(unsigned frame, float seconds) const noexcept
		{
			return advanced != frame && std::isfinite(seconds) && seconds > 0 ? seconds : 0.f;
		}

		bool Retarget(unsigned extent) noexcept
		{
			if (!rendered || !inputs.flare || inputs.target == extent)
				return false;
			inputs.target = extent;
			return true;
		}

		bool Cached(unsigned frame, bool meter, bool resized, const Inputs& current) const noexcept
		{
			return !resized && rendered == frame && (measured == frame) == meter && current == inputs;
		}

		MeterStep Next(unsigned frame, bool meter, bool resized, bool cut) const noexcept
		{
			if (!meter)
				return MeterStep::Off;
			if (!resized && measured == frame)
				return MeterStep::Reuse;
			return resized || cut || !measured || *measured + 1 != frame ? MeterStep::Reset : MeterStep::Advance;
		}

		void Complete(unsigned frame, MeterStep step, const Inputs& current) noexcept
		{
			inputs = current;
			rendered = advanced = frame;
			if (step == MeterStep::Off)
				measured.reset();
			else
				measured = frame;
		}
	};

	struct FocusFrame
	{
		unsigned number;
		bool depth{ true }, shared{ true }, resized{}, cut{}, menuChanged{};

		bool Skip() const noexcept { return !depth || !shared; }
		bool Reuse(std::optional<unsigned> last) const noexcept { return !Skip() && !resized && !menuChanged && last == number; }

		bool Reset(std::optional<unsigned> last) const noexcept
		{
			return resized || cut || !last || *last + 1 != number || menuChanged;
		}
	};

	struct FocusHistory
	{
		float metres{};
		unsigned completed{};

		void Reset(float fallback) noexcept
		{
			metres = fallback;
			completed = 0;
		}

		void Complete(unsigned frame, float kilometres) noexcept
		{
			const float distance = kilometres * 1000.f;
			if (frame >= completed && std::isfinite(distance) && distance > 0) {
				metres = distance;
				completed = frame;
			}
		}
	};

	struct ExposureReading
	{
		float iso{}, ev100{};
		int limit{};
		unsigned mode{};

		float Gain() const noexcept { return std::exp2(-ev100) / 1.2f; }
	};

	struct Settings
	{
		CurveId currentTonemapper = CurveId::kGT7;
		bool enableTonemap = true;
		bool enableAutoHDR = true;
		bool native_hdr = true;
		std::array<float, 8> tonemapParams = { 0, 0, 0, 0, 0, 0, 0, 0 };
		unsigned processColorSpace = 5;
		bool useLog = true;
		unsigned logType = 0;
		bool invertLog = true;
		bool skipLUT = false;
		bool skipLDR = false;
		float input_gamma = 1.0f;
		std::array<float, 3> gameCinematicBlend = { 1, 1, 1 };
		float gameFadeBlend = 1.0f;
		std::array<float, 3> exposureTemperatureTint = { 1, 65, 0 };
		std::array<float, 3> oklchSaturation = { 1, 1, 0 };
		std::array<float, 3> oklchColorMixer0 = { 0, 1, 0 };
		std::array<float, 3> oklchColorMixer1 = { 0, 1, 0 };
		std::array<float, 3> oklchColorMixer2 = { 0, 1, 0 };
		std::array<float, 3> oklchColorMixer3 = { 0, 1, 0 };
		std::array<float, 3> oklchColorMixer4 = { 0, 1, 0 };
		std::array<float, 3> oklchColorMixer5 = { 0, 1, 0 };
		std::array<float, 3> oklchColorMixer6 = { 0, 1, 0 };
		std::array<float, 3> slope = { 1, 1, 1 };
		std::array<float, 3> power = { 1, 1, 1 };
		std::array<float, 3> cdlOffset = { 0, 0, 0 };
		std::array<float, 3> channel_contrast = { 1, 1, 1 };
		std::array<float, 3> channel_pivot = { 0.18f, 0.18f, 0.18f };
		std::array<float, 3> shadowsGain = { 1, 1, 1 };
		std::array<float, 3> shadowsOffset = { 0, 0, 0 };
		std::array<float, 3> midtonesGain = { 1, 1, 1 };
		std::array<float, 3> midtonesOffset = { 0, 0, 0 };
		std::array<float, 3> highlightsGain = { 1, 1, 1 };
		std::array<float, 3> highlightsOffset = { 0, 0, 0 };
		std::array<float, 4> shadowsHighlightsRange = { 0, 0.3f, 0.55f, 1 };
		std::array<float, 4> lift = { 0, 0, 0, 0 };
		std::array<float, 4> gamma = { 0, 0, 0, 0 };
		std::array<float, 4> gain = { 1, 1, 1, 1 };
		std::string displayLutPath0{};
		std::string displayLutPath1{};
		std::string displayLutPath2{};
		std::string displayLutPath3{};
		unsigned displayLutInput0{};
		unsigned displayLutInput1{};
		unsigned displayLutInput2{};
		unsigned displayLutInput3{};
		unsigned displayLutOutput0{};
		unsigned displayLutOutput1{};
		unsigned displayLutOutput2{};
		unsigned displayLutOutput3{};
		unsigned displayLutLog0{};
		unsigned displayLutLog1{};
		unsigned displayLutLog2{};
		unsigned displayLutLog3{};
		bool displayLutHDR0{};
		bool displayLutHDR1{};
		bool displayLutHDR2{};
		bool displayLutHDR3{};
		std::string finishingLutPath0{};
		std::string finishingLutPath1{};
		std::string finishingLutPath2{};
		std::string finishingLutPath3{};
		std::array<float, 4> displayLutWeights = {};
		std::array<float, 4> finishingLutWeights = {};
		std::array<float, 4> finishingLutStrength = { 1, 1, 1, 1 };
		std::string LutPath = {};
		float lut_strength = 1.0f;
		bool lut_per_channel = false;
		std::array<float, 3> InputMin = { 0, 0, 0 };
		std::array<float, 3> InputMax = { 1, 1, 1 };
		std::array<float, 8> odrt_0 = { 0, 0, 1, 1, 100, 0.13f, 0.5f, 10 };
		std::array<float, 8> odrt_1 = { 1.66f, 0.5f, 0.003f, 0.005f, 0, 0, 1, 4 };
		std::array<float, 8> odrt_2 = { 0, 0, 0.5f, 2, 0.25f, 0.35f, 0.25f, 0.55f };
		std::array<float, 8> odrt_3 = { 1, 0.25f, 0.5f, 0, 0.1f, 0.25f, 0.5f, 0 };
		std::array<float, 8> odrt_4 = { 1, 0.06f, 0.08f, 0.06f, 1, 0.4f, 0.25f, 0.5f };
		std::array<float, 8> odrt_5 = { -0.8f, 0.35f, 0.4f, 1, 0, -2.5f, -1.5f, -1.5f };
		std::array<float, 8> odrt_6 = { 0.5f, 0.35f, 1, -0.5f, -1.25f, -1.25f, -0.25f, 1 };
		std::array<float, 8> odrt_7 = { 1, 0.3f, 1, 0.6f, 0.6f, 0.35f, 1, 0.66f };
		std::array<float, 8> odrt_8 = { 1, 1, 0.25f, 1, 0, 1, 0, 1 };

		settings::Float8 CurveValues() const noexcept
		{
			return tonemapParams[0] > 0 ? tonemapParams : kCurveParams[static_cast<unsigned>(currentTonemapper)].defaults;
		}

		bool use_gt7 = true;
		float exposure_ev = 0.0f;
		float bloom_scale = 1.0f;
		bool custom_bloom = true;
		float Threshold = -1.0f;
		float UpsampleRadius = 3.0f;
		float BlendFactor = 0.009f;
		std::array<float, 8> MipBlendFactor{ 1, 1, 0.9f, 0.75f, 0.5f, 0.25f, 0, 0 };
		bool auto_exposure = true;
		float histogram_strength = 0.35f;
		bool TimeOfDayExposure = false;
		float ExposureCompensation = 0.0f;
		float PurkinjeStartEV = 1.5f;
		float PurkinjeMaxEV = -1.0f;
		float PurkinjeStrength = 0.0f;
		float AdaptSpeed = 1.5f;
		std::array<float, 2> AdaptArea{ 0.6f, 0.6f };
		std::array<float, 2> AdaptationRange{ -3.0f, 0.0f };
		std::array<float, 2> InteriorAdaptationRange{ -4.0f, 0.0f };
		bool skyrim_scenes = false;
		bool ease_weather = false;
		float InteriorBloomThreshold = 2.f;
		float InteriorFlareThreshold = 7.f;
		std::array<float, 2> DawnAdaptationRange{ 0.0f, 1.0f };
		std::array<float, 2> SunriseAdaptationRange{ -4.0f, -1.0f };
		std::array<float, 2> DayAdaptationRange{ -2.0f, 0.0f };
		std::array<float, 2> SunsetAdaptationRange{ -4.0f, -1.0f };
		std::array<float, 2> DuskAdaptationRange{ 0.0f, 1.0f };
		std::array<float, 2> NightAdaptationRange{ -1.5f, 0.5f };
		bool local_exposure = true;
		float Exposure = 0.7f;
		float Strength = 1.0f;
		float HighlightContrast = 0.75f;
		float ShadowContrast = 0.8f;
		float DetailStrength = 1.0f;
		float BaseBlend = 0.6f;
		float BlurredLuminanceKernelSize = 50.0f;
		float MiddleGreyBias = 0.0f;
		float HighlightThreshold = 1.0f;
		float HighlightThresholdStrength = 1.0f;
		float ShadowThreshold = 1.0f;
		float ShadowThresholdStrength = 1.0f;
		float contrast = 1.0f;
		float pivot = 0.18f;
		float saturation = 1.0f;
		float output_gamma = 1.0f;
		float gameTintBlend = 1.0f;
		bool FollowGameCamera = false;
		bool DriveWorldFOV = false;
		unsigned FilmbackPreset = 3;
		float SensorHeightMM = 24;
		unsigned GateFit = 0;
		unsigned MaxSources = 8u;
		float LensIntensity = 1.f;
		float LensThresholdEV = 3.f;
		bool ImageEffects = true;
		bool Diffraction = true;
		float StarburstSize = 10.f;
		float StarburstIntensity = .02f;
		float DirtOpacity = 1.f;
		float DirtDensity = 1.f;
		float DirtSize = 1.f;
		float LensScratchLength = 1.f;
		float ScratchSpread = 180.f;
		float SurfaceScatter = .25f;
		float GhostDiffraction = .6f;
		float AlignmentVariation = .2f;
		bool physical_lens = false;
		unsigned LensPreset = 0;
		float LensFNumber = 5.6f;
		unsigned LensBlades = 0;
		float LensRotation = 0;
		float Coating = 1;
		float FocusDistanceM = 0;
		float ZoomPosition = 0;
		bool lens_flare = false;
		unsigned GhostModeInt = 0;
		unsigned FlareBlurIterations = 1;
		bool FlareThreshold = true;
		bool FlareGhosts = true;
		bool FlareBlur = true;
		unsigned FlareResolution = 512;
		float FlareKernelScale = .1f;
		float FlareFStop = 14.3f;
		unsigned FlareBlades = 6;
		float FlareRotation = 0;
		unsigned GhostMask = 255;
		std::array<float, 8> ghost_kernels{ 1, 1, 1, 1, 1, 1, 1, 1 };
		std::array<float, 4> GhostColor0{ 1, .8f, .4f, 1 };
		std::array<float, 4> GhostColor1{ 1, 1, .6f, 1 };
		std::array<float, 4> GhostColor2{ .8f, .8f, 1, 1 };
		std::array<float, 4> GhostColor3{ .5f, 1, .4f, 1 };
		std::array<float, 4> GhostColor4{ .5f, .8f, 1, 1 };
		std::array<float, 4> GhostColor5{ .9f, 1, .8f, 1 };
		std::array<float, 4> GhostColor6{ 1, .8f, .4f, 1 };
		std::array<float, 4> GhostColor7{ .9f, .7f, .7f, 1 };
		bool GLocalMask = true;
		std::array<float, 3> Tint{ 1.0f, 0.85f, 0.7f };
		std::array<float, 8> ghost_scales{ -1.5f, 2.5f, -5.0f, 10.0f, 0.7f, -0.4f, -0.2f, -0.1f };
		float Intensity = 0.25f;
		float ThresholdEV = 3.0f;
		float ThresholdRange = 1.0f;
		float GhostStrength = 0.3f;
		float GhostChromaShift = 0.015f;
		float HaloStrength = 0.2f;
		float HaloRadius = 0.5f;
		float HaloWidth = 0.5f;
		float HaloCompression = 0.65f;
		float HaloChromaShift = 0.015f;
		bool camera = false;
		float LensDistortion = 0.12f;
		float LensFOV = 90.0f;
		std::array<float, 3> ChromaticAberration{ -1.6f, -0.8f, 0.0f };
		float AberrationFalloff = 3.5f;
		float BlurRadius = 25.0f;
		float BlurStrength = 1.0f;
		float BlurFalloff = 10.0f;
		float GrainIntensity = 0.08f;
		float GrainSize = 1.25f;
		float GrainColor = 0.15f;
		bool border = false;
		std::array<float, 3> BorderColor{};
		std::array<float, 4> Scale{};
		float DepthThreshold = 0.0f;
		bool vignette = true;
		float FocalLength = 1.0f;
		float Anamorphism = 1.0f;
		float Power = 3.0f;
		std::array<float, 2> FocusCoord{ 0.5f, 0.5f };
		bool depth_of_field = false;
		bool AutoFocus = true;
		bool targetFocus = false;
		bool consoleSelection = true;
		float targetFocusFocalLength = 50.f;
		float ManualFocusPlane = 0.4f;
		float TransitionSpeed = 0.5f;
		bool focus_real_time = false;
		float focus_length_mm = 50.0f;
		float SensorWidthMM = 36.0f;
		float FNumber = 5.6f;
		float FarPlaneMaxBlur = 1.0f;
		float NearPlaneMaxBlur = 0.2f;
		float MaxNearCoCRadius = 0.025f;
		float MaxFarCoCRadius = 0.025f;
		float NearFarDistanceCompensation = 1.0f;
		bool UseAdaptiveGather = true;
		unsigned GatherQuality = 0u;
		float BlurQuality = 7.0f;
		float BokehBusyFactor = 0.5f;
		float HighlightBoost = 0.0f;
		float PostBlurSmoothing = 0.0f;
		float PetzvalStrength = 0.0f;
		unsigned HighlightShape = 0;
		std::string BokehPath;
		float HighlightShapeRotationAngle = 0.0f;
		unsigned BokehBladeCount = 6u;
		float BokehBladeRoundness = 1.0f;
		bool physical_glare = false;
		float GlareThresholdEV = 8.0f;
		float GlareIntensity = 0.1f;
		unsigned ApertureMode = 0;
		unsigned ApertureBlades = 6;
		float ApertureRotation = 0.f;
		float ScatterStrength = 1.f;
		unsigned FFTResolution = 1024;
		float FresnelExponent = 0.f;
		float ChromaticSpread = 1.f;
		float FStop = 2.8f;
		float SphericalAberration = 0.f;
		float KernelScale = 1.0f;
		float PSFSharpness = 0.49f;
		float PSFNoiseFloor = 0.001f;
		float PaddingRatio = 0.25f;
		bool EnableEyelashes = true;
		unsigned EyelashCount = 40;
		float EyelashLength = 0.4f;
		float EyelashCurvature = 0.3f;
		unsigned ParticleCount = 200;
		float ParticleSize = 1.5f;
		unsigned GratingCount = 200;
		float GratingStrength = 0.5f;
		float TearFilmStrength = 0.78f;
		float TearFilmSpeed = 2.f;
		unsigned TearFilmComplexity = 8;
		unsigned SutureBranches = 3;
		float SutureStrength = 0.5f;
		float SutureWidth = 2.f;
		unsigned StarburstCount = 48;
		float StarburstStrength = 0.8f;
		float StarburstIrregularity = 0.3f;
		unsigned DustCount = 295;
		float DustSize = 2.4f;
		unsigned BladeRoughnessFreq = 20;
		float BladeRoughnessAmp = 0.3f;
		unsigned ScratchCount = 4;
		float ScratchOpacity = 0.31f;
		float ScratchLength = 0.79f;
		float ScratchWidth = 2.f;
		bool motion_blur = false;
		unsigned SampleCount = 8;
		unsigned ScalePreset = 4;
		bool cinematic_camera = false;
		float ShutterAngleDeg = 180.f;
		unsigned camera_exposure = 0;
		float ISO = 100.f;
		float MinISO = 25.f;
		float MaxISO = 12800.f;
		float FrameRate = 24.f;
		float ExposureCompensationEV = 0.f;

		static constexpr float kCameraTarget = 0.125f / 1.2f;

		float BaseEV(float aperture) const noexcept
		{
			const float shutter = ShutterAngleDeg / (360.f * FrameRate);
			return std::log2(aperture * aperture / shutter);
		}

		ExposureReading ReadExposure(float aperture, float luminance) const noexcept
		{
			const float ev = BaseEV(aperture);
			if (camera_exposure == 2)
				return { ISO, ev - std::log2(ISO / 100.f), 0, camera_exposure };
			if (camera_exposure != 1 || !std::isfinite(luminance) || luminance < 0)
				return {};

			// Invert the meter before its ISO clamp so the UI can report which limit was hit.
			const float requested = 12.5f * std::exp2(ev + ExposureCompensationEV) / std::max(luminance, 1e-5f);
			const float iso = std::clamp(requested, MinISO, MaxISO);
			return { iso, ev - std::log2(iso / 100.f), requested < MinISO ? -1 : requested > MaxISO ? 1 :
																									  0,
				camera_exposure };
		}

		std::array<float, 2> CameraRange(float aperture) const noexcept
		{
			// FO4's existing meter consumes limits in EV100. Equal limits fix the exposure for manual ISO.
			const float ev = BaseEV(aperture);
			if (camera_exposure == 2) {
				const float manual = ev - std::log2(ISO / 100.f);
				return { manual, manual };
			}
			return { ev + ExposureCompensationEV - std::log2(MaxISO / 100.f),
				ev + ExposureCompensationEV - std::log2(MinISO / 100.f) };
		}

		float LensFocus(const FocusHistory& history) const noexcept
		{
			return FollowGameCamera ? history.metres : FocusDistanceM;
		}

		unsigned ApertureShape() const noexcept { return FollowGameCamera ? 0u : HighlightShape; }

		float GateWidth(float aspect) const noexcept
		{
			if (!FollowGameCamera)
				return SensorWidthMM;
			constexpr float widths[]{ 36.f, 24.89f, 23.6f };
			constexpr float heights[]{ 24.f, 18.66f, 15.7f };
			if (GateFit == 1)
				return (FilmbackPreset < 3 ? heights[FilmbackPreset] : SensorHeightMM) * aspect;
			return FilmbackPreset < 3 ? widths[FilmbackPreset] : SensorWidthMM;
		}

		float RequestedFov(float aspect) const noexcept
		{
			if (!FollowGameCamera || !DriveWorldFOV || !std::isfinite(aspect) || aspect <= 0)
				return 0;
			// FO4 stores a 16:9 horizontal angle. The renderer preserves its vertical angle
			// when the viewport widens, so invert that adjustment before writing worldFOV.
			const float halfAngle = std::atan(GateWidth(aspect) / (2 * focus_length_mm));
			const float radians = std::numbers::pi_v<float> / 360.f;
			const float tangent = std::tan(std::clamp(halfAngle, 5.f * radians, 150.f * radians));
			return std::atan(tangent * (16.f / 9.f) / aspect) / radians;
		}

		CameraOptics ResolveOptics(float projectionScale, float aspect = 1.f) const noexcept
		{
			// Use the actual world projection, including zoom and any external changes.
			const float width = GateWidth(aspect);
			const bool follow = FollowGameCamera && std::isfinite(projectionScale) && projectionScale > 0;
			const float ratio = 0.5f * projectionScale;
			const bool lensGlare = physical_glare && GlareIntensity > 0 && ApertureMode == 0;
			return {
				follow ? std::clamp(width * ratio, 1.0f, 300.0f) : focus_length_mm,
				follow ? std::clamp(2.0f * std::atan(1.0f / projectionScale) * 180.0f / std::numbers::pi_v<float>, 20.0f, 160.0f) : LensFOV,
				follow ? std::clamp(ratio, 0.1f, 2.0f) : FocalLength,
				FNumber,
				FollowGameCamera && lensGlare ? std::min(BokehBladeCount, 10u) : BokehBladeCount,
				std::remainder(HighlightShapeRotationAngle, 1.0f) * 360.0f,
				width
			};
		}

		float FocusLength(float focalLength, bool looksMenu) const noexcept
		{
			if (FollowGameCamera)
				return focalLength;
			// Match the independent DoF portrait setting without changing the world FOV.
			if (looksMenu)
				return 18.f;
			return targetFocus ? targetFocusFocalLength : focalLength;
		}

		float FocusBlend(float seconds) const noexcept
		{
			// Skyrim advances once per rendered frame. The FO4 option keeps the 60 Hz response over time.
			if (!focus_real_time)
				return TransitionSpeed;
			if (!std::isfinite(seconds) || seconds <= 0)
				return 0;
			return 1.0f - std::pow(1.0f - TransitionSpeed, 60.0f * seconds);
		}

		float MotionScale() const noexcept
		{
			return cinematic_camera || camera_exposure ? std::clamp(300.f * ShutterAngleDeg / 180.f, 10.f, 800.f) : 100.f * static_cast<float>(ScalePreset + 1);
		}

		const std::array<float, 2>& MeterRange(bool a_interior) const noexcept
		{
			return a_interior ? InteriorAdaptationRange : AdaptationRange;
		}

		bool UsesImageSpaceMeter(bool a_interior) const noexcept { return !camera_exposure && !a_interior && TimeOfDayExposure && UsesHistogram(); }
		bool UsesLocalExposure() const noexcept { return local_exposure && (Strength > 0.0f || !UsesHistogram()); }
		bool UsesHistogram() const noexcept { return camera_exposure || (auto_exposure && histogram_strength > 0.0f && AdaptArea[0] > 0.0f && AdaptArea[1] > 0.0f); }
	};

	inline constexpr std::array kGhostColors{
		&Settings::GhostColor0, &Settings::GhostColor1, &Settings::GhostColor2, &Settings::GhostColor3, &Settings::GhostColor4, &Settings::GhostColor5, &Settings::GhostColor6, &Settings::GhostColor7
	};
	// Scene layers blend the weight vectors. The file and colour space stay fixed per slot.
	struct GradeSlot
	{
		std::string Settings::* display;
		unsigned Settings::* input;
		unsigned Settings::* output;
		unsigned Settings::* transfer;
		bool Settings::* hdr;
		std::string Settings::* finishing;
	};
	inline constexpr std::array kGradeSlots{
		GradeSlot{ &Settings::displayLutPath0, &Settings::displayLutInput0, &Settings::displayLutOutput0, &Settings::displayLutLog0, &Settings::displayLutHDR0, &Settings::finishingLutPath0 },
		GradeSlot{ &Settings::displayLutPath1, &Settings::displayLutInput1, &Settings::displayLutOutput1, &Settings::displayLutLog1, &Settings::displayLutHDR1, &Settings::finishingLutPath1 },
		GradeSlot{ &Settings::displayLutPath2, &Settings::displayLutInput2, &Settings::displayLutOutput2, &Settings::displayLutLog2, &Settings::displayLutHDR2, &Settings::finishingLutPath2 },
		GradeSlot{ &Settings::displayLutPath3, &Settings::displayLutInput3, &Settings::displayLutOutput3, &Settings::displayLutLog3, &Settings::displayLutHDR3, &Settings::finishingLutPath3 }
	};

	inline constexpr std::array kMixer{
		&Settings::oklchColorMixer0, &Settings::oklchColorMixer1, &Settings::oklchColorMixer2, &Settings::oklchColorMixer3, &Settings::oklchColorMixer4, &Settings::oklchColorMixer5, &Settings::oklchColorMixer6
	};
	inline constexpr std::array kOpenDrtRows{
		&Settings::odrt_0, &Settings::odrt_1, &Settings::odrt_2, &Settings::odrt_3, &Settings::odrt_4, &Settings::odrt_5, &Settings::odrt_6, &Settings::odrt_7, &Settings::odrt_8
	};
	static_assert(kOpenDrtRows.size() * 8 == kDrtParams.size());

	inline constexpr std::array<std::string_view, 6> kScenePeriods{ "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night" };
	inline constexpr std::array kPeriodRanges{
		&Settings::DawnAdaptationRange, &Settings::SunriseAdaptationRange, &Settings::DayAdaptationRange,
		&Settings::SunsetAdaptationRange, &Settings::DuskAdaptationRange, &Settings::NightAdaptationRange
	};
	static_assert(kScenePeriods.size() == kPeriodRanges.size());

	inline void Normalize(Settings& a_values)
	{
		for (auto& coord : a_values.FocusCoord)
			coord = std::clamp(coord, 0.0f, 1.0f);
		for (auto& color : a_values.Tint)
			color = std::clamp(color, 0.0f, 1.0f);
		for (auto& scale : a_values.ghost_scales)
			scale = std::clamp(scale, -15.0f, 15.0f);
		for (auto& shift : a_values.ChromaticAberration)
			shift = std::clamp(shift, -5.0f, 5.0f);
		for (auto& channel : a_values.BorderColor)
			channel = std::clamp(channel, 0.0f, 1.0f);
		for (auto& edge : a_values.Scale)
			edge = std::clamp(edge, 0.0f, 0.5f);
		auto& s = a_values;
		s.FlareResolution = std::bit_ceil(std::clamp(s.FlareResolution, 128u, 1024u));
		for (auto& scale : s.ghost_kernels)
			scale = std::clamp(scale, .1f, 4.f);
		for (auto member : kGhostColors)
			for (auto& channel : s.*member)
				channel = std::clamp(channel, 0.f, 1.f);
		s.FFTResolution = std::bit_ceil(std::clamp(s.FFTResolution, 128u, 1024u));
		for (auto* values : { &s.displayLutWeights, &s.finishingLutWeights, &s.finishingLutStrength })
			for (auto& value : *values)
				value = std::clamp(value, 0.f, 1.f);
		auto& params = s.tonemapParams;
		if (params[0] > 0) {
			const auto& curve = kCurveParams[static_cast<unsigned>(s.currentTonemapper)];
			// Older PsychoV presets only stored exposure. Version 35 divides by contrast.
			if (s.currentTonemapper == CurveId::kPsychoV && params[3] <= 0) {
				const auto exposure = params[0];
				params = curve.defaults;
				params[0] = exposure;
			}
			params[0] = std::clamp(params[0], 0.0625f, 16.0f);
			for (std::size_t i = 0; i < curve.controls.size(); ++i)
				params[i + 1] = curve.controls[i].label.empty() ? curve.defaults[i + 1] : curve.controls[i].Limit(params[i + 1]);
			// Avoid zero denominators at the endpoints of the filmic curves.
			switch (s.currentTonemapper) {
			default:
				break;
			case CurveId::kReinhardExt:
			case CurveId::kAldridge:
				params[1] = std::max(params[1], 0.0001f);
				break;
			case CurveId::kLottes:
				params[4] = std::clamp(params[4], 0.001f, 0.999f);
				params[5] = std::clamp(params[5], 0.001f, 0.999f);
				break;
			case CurveId::kDay:
				params[3] = std::clamp(params[3], 0.001f, 4.999f);
				params[1] = std::min(params[1], params[3] - 0.001f);
				params[2] = std::max(params[2], params[3] + 0.001f);
				params[4] = std::min(params[4], 0.999f);
				params[5] = std::min(params[5], 0.999f);
				break;
			case CurveId::kUchimura:
				params[2] = std::max(params[2], 0.001f);
				params[3] = std::clamp(params[3], 0.001f, params[1] - 0.001f);
				break;
			}
		} else
			params = {};
		for (std::size_t i = 0; i < kDrtParams.size(); ++i) {
			auto& value = (s.*kOpenDrtRows[i / 8])[i % 8];
			value = kDrtParams[i].Limit(value);
		}
		const auto limit = [](auto& values, float low, float high) {
			for (auto& x : values) x = std::clamp(x, low, high);
		};
		limit(s.gameCinematicBlend, 0, 1);
		limit(s.slope, 0, 2);
		limit(s.power, 0, 2);
		limit(s.cdlOffset, -1, 1);
		limit(s.channel_contrast, 0, 2);
		limit(s.channel_pivot, 0.001f, 1);
		limit(s.lift, -1, 1);
		limit(s.gamma, -1.5f, 1.5f);
		limit(s.gain, 0, 2);
		for (auto* zone : { &s.shadowsGain, &s.midtonesGain, &s.highlightsGain }) limit(*zone, 0, 2);
		for (auto* zone : { &s.shadowsOffset, &s.midtonesOffset, &s.highlightsOffset }) limit(*zone, -0.5f, 0.5f);
		auto& bounds = s.shadowsHighlightsRange;
		std::ranges::sort(bounds);
		for (std::size_t i = 0; i < bounds.size(); ++i)
			bounds[i] = std::min(std::max(bounds[i], i == 0 ? 0.0f : bounds[i - 1] + 0.001f), 1.0f - 0.001f * static_cast<float>(3 - i));
		auto& white = s.exposureTemperatureTint;
		white[0] = std::clamp(white[0], 0.0625f, 16.0f);
		white[1] = std::clamp(white[1], 10.0f, 150.0f);
		white[2] = std::clamp(white[2], -1.0f, 1.0f);
		s.oklchSaturation[0] = std::clamp(s.oklchSaturation[0], 0.0f, 2.0f);
		s.oklchSaturation[1] = std::clamp(s.oklchSaturation[1], 0.0f, 3.0f);
		s.oklchSaturation[2] = std::clamp(s.oklchSaturation[2], -1.0f, 1.0f);
		for (auto member : kMixer) {
			auto& hue = s.*member;
			hue[0] = std::clamp(hue[0], -1.0f, 1.0f);
			hue[1] = std::clamp(hue[1], 0.0f, 3.0f);
			hue[2] = std::clamp(hue[2], -1.0f, 1.0f);
		}
		for (std::size_t i = 0; i < 3; ++i) {
			if (s.InputMax[i] - s.InputMin[i] < 0.00001f || !std::isfinite(s.InputMax[i] - s.InputMin[i])) {
				s.InputMin[i] = 0;
				s.InputMax[i] = 1;
			}
		}
		for (auto& weight : a_values.MipBlendFactor)
			weight = std::clamp(weight, 0.0f, 1.0f);
		a_values.MaxISO = std::max(a_values.MinISO, a_values.MaxISO);
		for (auto& extent : a_values.AdaptArea)
			extent = std::clamp(extent, 0.0f, 1.0f);
		const auto normalizeRange = [](auto& range) {
			for (auto& ev : range)
				ev = std::clamp(ev, -10.0f, 21.0f);
			if (range.front() > range.back())
				std::swap(range.front(), range.back());
		};
		normalizeRange(a_values.AdaptationRange);
		normalizeRange(a_values.InteriorAdaptationRange);
		for (auto member : kPeriodRanges)
			normalizeRange(a_values.*member);
	}
}
