#pragma once

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <d3d11_4.h>
#include <d3d12.h>

#include <cstdint>
#include <type_traits>
#include <windows.h>

// Mirrors the Creation Engine Raytracing (CERT) runtime's exported API (src/API.h and src/Types/*).
// Layouts must stay in sync with CreationEngineRaytracing.dll; field names and defaults follow it.
namespace cs::render::cert
{
	struct Float2
	{
		float x = 0.0f;
		float y = 0.0f;
		bool operator==(const Float2&) const = default;
	};

	struct Float3
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		bool operator==(const Float3&) const = default;
	};

	enum class Mode : std::int32_t
	{
		kNone,
		kGlobalIllumination,
		kPathTracing,
		kDebug
	};

	enum class Denoiser : std::int32_t
	{
		kNone,
		kNRDReblur,
		kNRDRelax,
		kDLSSRR,
		kAccumulation
	};

	struct GeneralSettings
	{
		Denoiser denoiser = Denoiser::kNRDReblur;
		Mode mode = Mode::kNone;
		bool raytracedShadows = false;
	};

	enum class RussianRoulette : std::int32_t
	{
		kDisabled,
		kStandard,
		kEnhanced
	};

	struct RaytracingSettings
	{
		int bounces = 2;
		int samplesPerPixel = 1;
		RussianRoulette russianRoulette = RussianRoulette::kStandard;
		float resolutionScale = 1.0f;
		bool waterIndirectLighting = true;
	};

	struct NRDSettings
	{
		std::uint32_t historyFixFrameNum = 3;
		std::uint32_t historyFixBasePixelStride = 14;
		std::uint32_t historyFixAlternatePixelStride = 14;
		float fastHistoryClampingSigmaScale = 2.0f;
		float diffusePrepassBlurRadius = 30.0f;
		float specularPrepassBlurRadius = 50.0f;
		float minHitDistanceWeight = 0.1f;
		float lobeAngleFraction = 0.15f;
		float roughnessFraction = 0.15f;
		bool enableAntiFirefly = true;
	};

	struct NRDReblurSettings
	{
		std::uint32_t maxAccumulatedFrameNum = 30;
		std::uint32_t maxFastAccumulatedFrameNum = 6;
		std::uint32_t maxStabilizedFrameNum = 30;
		float minBlurRadius = 1.0f;
		float maxBlurRadius = 30.0f;
		float planeDistanceSensitivity = 0.02f;
		float fireflySuppressorMinRelativeScale = 2.0f;
		bool usePrepassOnlyForSpecularMotionEstimation = false;
		bool returnHistoryLengthInsteadOfOcclusion = false;
	};

	struct NRDRelaxSettings
	{
		float diffuseAccumulationSeconds = 0.8f;
		float specularAccumulationSeconds = 0.8f;
		std::uint32_t diffuseMaxAccumulatedFrameNum = 30;
		std::uint32_t specularMaxAccumulatedFrameNum = 30;
		std::uint32_t diffuseMaxFastAccumulatedFrameNum = 6;
		std::uint32_t specularMaxFastAccumulatedFrameNum = 6;
		float diffusePhiLuminance = 2.0f;
		float specularPhiLuminance = 1.0f;
		std::uint32_t atrousIterationNum = 5;
		float specularVarianceBoost = 0.0f;
		float specularLobeAngleSlack = 0.15f;
		float depthThreshold = 0.003f;
		bool enableRoughnessEdgeStopping = true;
		float antilagAccelerationAmount = 0.3f;
		float antilagSpatialSigmaScale = 4.5f;
		float antilagTemporalSigmaScale = 0.5f;
		float antilagResetAmount = 0.5f;
		float confidenceDrivenRelaxationMultiplier = 0.5f;
		float confidenceDrivenLuminanceEdgeStoppingRelaxation = 0.5f;
		float confidenceDrivenNormalEdgeStoppingRelaxation = 0.5f;
		float luminanceEdgeStoppingRelaxation = 0.5f;
		float normalEdgeStoppingRelaxation = 0.3f;
		float roughnessEdgeStoppingRelaxation = 1.0f;
	};

	struct MaterialSettings
	{
		Float2 roughness = { 0.0f, 1.0f };
		Float2 metalness = { 0.0f, 1.0f };
	};

	// Colour of the night directional lights (moons)
	enum class CelestialColorMode : std::int32_t
	{
		kDefault,  // Native directional light colour
		kHue,      // Moon base colours, brightness from the native directional light
		kAbsolute  // Moon base colours and intensities
	};

	struct LightingSettings
	{
		float directional = 5.0f;
		float point = 5.0f;
		bool lodDimmer = false;
		float emissive = 5.0f;
		float effect = 5.0f;
		float sky = 5.0f;
		CelestialColorMode celestialColors = CelestialColorMode::kDefault;
	};

	struct SHaRCSettings
	{
		bool enabled = false;
		float sceneScale = 1.0f;
		int accumFrameNum = 10;
		int staleFrameNum = 64;
		float radianceScale = 1e3f;
	};

	struct RISSettings
	{
		bool enabled = true;
		int maxCandidates = 4;
	};

	enum class DiffuseBRDF : std::int32_t
	{
		kLambert,
		kBurley,
		kOrenNayar,
		kGotanda,
		kChan
	};

	enum class HairBSDF : std::int32_t
	{
		kNone,
		kChiangBSDF,
		kFarFieldBCSDF
	};

	struct SSSSettings
	{
		bool enabled = false;
		int sampleCount = 1;
		float maxSampleRadius = 1.0f;
		bool enableTransmission = true;
		bool materialOverride = false;
		Float3 overrideTransmissionColor = { 1.0f, 0.735f, 0.612f };
		Float3 overrideScatteringColor = { 1.0f, 1.0f, 1.0f };
		float overrideScale = 40.0f;
		float overrideAnisotropy = -0.5f;
	};

	struct AdvancedSettings
	{
		std::uint32_t numWorkerThreads = 8;
		float texLODBias = -1.0f;
		bool variableUpdateRate = true;
		bool ggxEnergyConservation = true;
		bool perLightTLAS = false;
		bool shaderExecutionReordering = true;
		RISSettings ris;
		HairBSDF hairBSDF = HairBSDF::kFarFieldBCSDF;
		float hairAzimuthalRoughness = 0.5f;
		DiffuseBRDF diffuseBRDF = DiffuseBRDF::kBurley;
		SSSSettings sss;
		bool stablePlanes = false;
	};

	struct WaterSettings
	{
		float absorptionScale = 1.0f;
	};

	enum class ReSTIRGIResamplingMode : std::int32_t
	{
		kNone = 0,
		kTemporal = 1,
		kSpatial = 2,
		kTemporalAndSpatial = 3,
		kFusedSpatiotemporal = 4,
	};

	enum class ReSTIRGIBiasCorrection : std::int32_t
	{
		kOff = 0,
		kBasic = 1,
		kRaytraced = 3
	};

	struct ReSTIRGISettings
	{
		bool enabled = false;
		ReSTIRGIResamplingMode resamplingMode = ReSTIRGIResamplingMode::kTemporalAndSpatial;
		float temporalDepthThreshold = 0.1f;
		float temporalNormalThreshold = 0.5f;
		int maxHistoryLength = 20;
		int maxReservoirAge = 100;
		bool enablePermutationSampling = true;
		bool enableFallbackSampling = true;
		ReSTIRGIBiasCorrection temporalBiasCorrection = ReSTIRGIBiasCorrection::kBasic;
		float spatialDepthThreshold = 0.1f;
		float spatialNormalThreshold = 0.5f;
		int spatialNumSamples = 2;
		float spatialSamplingRadius = 32.0f;
		ReSTIRGIBiasCorrection spatialBiasCorrection = ReSTIRGIBiasCorrection::kBasic;
		bool enableBoilingFilter = true;
		float boilingFilterStrength = 0.4f;
		bool enableFinalVisibility = true;
		bool enableFinalMIS = false;
	};

	// Resampled direct lighting for point and spot lights at primary hits (path tracing only)
	struct ReSTIRDISettings
	{
		bool enabled = false;
		int maxHistoryLength = 20;
		bool enablePermutationSampling = true;
		int spatialNumSamples = 2;
		int disocclusionNumSamples = 8;
		float spatialSamplingRadius = 32.0f;
		float depthThreshold = 0.1f;
		float normalThreshold = 0.5f;
		bool enableBoilingFilter = true;
		float boilingFilterStrength = 0.2f;
		bool discardInvisibleSamples = false;
	};

	enum class PTCullMode : std::uint32_t
	{
		kDisabled = 0,
		kEnabled = 1,
		kFull = 2
	};

	enum class TextureMode : std::uint32_t
	{
		kShare = 0,
		kExclusive = 1
	};

	struct ExperimentalSettings
	{
		PTCullMode pathTracingCull = PTCullMode::kEnabled;
		TextureMode textureMode = TextureMode::kShare;
		std::uint32_t textureCutOff = 0;
		bool globalLights = false;
		bool renderTreeLOD = false;
		bool renderGrass = false;
		bool godrayShadows = true;
	};

	enum class TimingMode : std::int32_t
	{
		kDisabled,
		kStandard,
		kExtended
	};

	struct DebugSettings
	{
		bool markers = false;
		TimingMode timings = TimingMode::kDisabled;
	};

	// Ray-traced visibility volume for volumetrics (fog, god rays, particles)
	struct VolumetricSettings
	{
		bool enabled = true;
		bool sunShadows = true;
		bool localLightShadows = true;
		bool halfRate = true;
		bool depthCulling = true;
		float sunRayLength = 32768.0f;
		float opaqueDistance = 8192.0f;
		float historyWeight = 0.9f;
	};

	struct Settings
	{
		bool enabled = true;
		GeneralSettings general;
		LightingSettings lighting;
		RaytracingSettings raytracing;
		NRDSettings nrd;
		NRDReblurSettings nrdReblur;
		NRDRelaxSettings nrdRelax;
		MaterialSettings material;
		SHaRCSettings sharc;
		AdvancedSettings advanced;
		WaterSettings water;
		ExperimentalSettings experimental;
		ReSTIRGISettings restirGI;
		DebugSettings debug;
		VolumetricSettings volumetric;
		ReSTIRDISettings restirDI;
	};

	// Mirrors CERT's interop/SharedData.hlsli FeatureData, the constant buffer its materials read.
	// CERT starts it zeroed; on Fallout 4 its materials read the hair block and the skin block.
	struct FeatureData
	{
		struct CPMSettings
		{
			std::uint32_t values[8];
		} extendedMaterial{};
		struct WetnessEffectsSettings
		{
			float occlusionViewProj[16];
			std::uint32_t values[32];
		} wetnessEffects{};
		struct CloudShadowsSettings
		{
			float opacity;
			float pad[3];
		} cloudShadows{};
		struct HairSpecularSettings
		{
			std::uint32_t enabled;
			float hairGlossiness;
			float specularMult;
			float diffuseMult;
			std::uint32_t enableTangentShift;
			float primaryTangentShift;
			float secondaryTangentShift;
			float hairSaturation;
			float specularIndirectMult;
			float diffuseIndirectMult;
			float baseColorMult;
			float transmission;
			std::uint32_t enableSelfShadow;
			float selfShadowStrength;
			float selfShadowExponent;
			float selfShadowScale;
			std::uint32_t hairMode;  // 0: Kajiya-Kay, 1: Marschner
			std::uint32_t pad[3];
		} hairSpecular{};
		struct ExtendedTranslucencySettings
		{
			std::uint32_t values[4];
		} extendedTranslucency{};
		struct LinearLightingSettings
		{
			std::uint32_t values[20];
		} linearLighting{};
		struct ExponentialHeightFogSettings
		{
			std::uint32_t values[48];
		} exponentialHeightFog{};
		struct LODBlendingSettings
		{
			std::uint32_t values[8];
		} lodBlending{};
		struct SkinData
		{
			float params[7][4];
		} skin{};
	};
	static_assert(sizeof(FeatureData::WetnessEffectsSettings) == 192);
	static_assert(sizeof(FeatureData::HairSpecularSettings) == 80);
	static_assert(sizeof(FeatureData::LinearLightingSettings) == 80);
	static_assert(sizeof(FeatureData::ExponentialHeightFogSettings) == 192);
	static_assert(sizeof(FeatureData) == 752);  // CERT drops updates of any other size

	struct RendererSettings
	{
		bool useRayQuery = true;
		bool validationLayer = false;
	};

	struct SharedTexture
	{
		ID3D12Resource* native = nullptr;
		ID3D11Texture2D* shared = nullptr;
	};

	// Function table bound from CreationEngineRaytracing.dll.
	struct Api
	{
		using InitializeRendererFn = bool (*)(RendererSettings*, ID3D11Device5*, ID3D12Device5*, ID3D12CommandQueue*, ID3D12CommandQueue*, ID3D12CommandQueue*);
		using InitializeFn = void (*)(Settings);
		using UpdateCameraFn = void (*)();
		using ExecuteFn = void (*)();
		using PostExecutionFn = std::uint32_t (*)();
		using SetResolutionFn = void (*)(std::uint32_t, std::uint32_t);
		using SetTextureFn = void (*)(void*);
		using UpdateSettingsFn = void (*)(Settings);
		using SetSharedTexturesFn = void (*)(void* albedo, void* normalRoughness, void* gnmao);
		using GetSharedTexturesFn = void (*)(SharedTexture& depth, SharedTexture& motionVector, SharedTexture& main);
		using UpdateJitterFn = void (*)(Float2);
		using GetAccumulatedFrameCountFn = std::uint32_t (*)();
		using GetSceneGraphCountersFn = void (*)(std::uint32_t& textures, std::uint32_t& models, std::uint32_t& instances);
		using ReloadShadersFn = void (*)();
		using UpdateFeatureDataFn = void (*)(void*, std::uint32_t);
		using GetRRInputFn = void (*)(void*& diffuseAlbedo, void*& specularAlbedo, void*& specularHitDistance);

		HMODULE module = nullptr;
		InitializeRendererFn InitializeRenderer = nullptr;
		InitializeFn Initialize = nullptr;
		UpdateCameraFn UpdateCamera = nullptr;
		ExecuteFn Execute = nullptr;
		PostExecutionFn PostExecution = nullptr;
		SetResolutionFn SetResolution = nullptr;
		SetTextureFn SetSkyHemisphere = nullptr;
		SetTextureFn SetWaterFlowMap = nullptr;
		UpdateSettingsFn UpdateSettings = nullptr;
		SetSharedTexturesFn SetSharedTextures = nullptr;
		GetSharedTexturesFn GetSharedTextures = nullptr;
		UpdateJitterFn UpdateJitter = nullptr;
		// Optional diagnostics; older runtimes may not export them.
		GetAccumulatedFrameCountFn GetAccumulatedFrameCount = nullptr;
		GetSceneGraphCountersFn GetSceneGraphCounters = nullptr;
		ReloadShadersFn ReloadShaders = nullptr;
		UpdateFeatureDataFn UpdateFeatureData = nullptr;
		GetRRInputFn GetRRInput = nullptr;

		static constexpr const wchar_t* kModuleName = L"CreationEngineRaytracing.dll";

		// Binds the already-loaded runtime; false names the first missing export.
		bool Bind(const char*& a_missing) noexcept
		{
			if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, kModuleName, &module) || !module) {
				a_missing = "CreationEngineRaytracing.dll";
				return false;
			}
			const auto load = [this](auto& a_fn, const char* a_name) {
				a_fn = reinterpret_cast<std::remove_reference_t<decltype(a_fn)>>(
					reinterpret_cast<void*>(GetProcAddress(module, a_name)));
				return a_fn != nullptr;
			};
#define CS_CERT_REQUIRE(name) \
	if (!load(name, #name)) { \
		a_missing = #name;    \
		return false;         \
	}
			CS_CERT_REQUIRE(InitializeRenderer)
			CS_CERT_REQUIRE(Initialize)
			CS_CERT_REQUIRE(UpdateCamera)
			CS_CERT_REQUIRE(Execute)
			CS_CERT_REQUIRE(PostExecution)
			CS_CERT_REQUIRE(SetResolution)
			CS_CERT_REQUIRE(SetSkyHemisphere)
			CS_CERT_REQUIRE(SetWaterFlowMap)
			CS_CERT_REQUIRE(UpdateSettings)
			CS_CERT_REQUIRE(SetSharedTextures)
			CS_CERT_REQUIRE(GetSharedTextures)
			CS_CERT_REQUIRE(UpdateJitter)
#undef CS_CERT_REQUIRE
			load(GetAccumulatedFrameCount, "GetAccumulatedFrameCount");
			load(GetSceneGraphCounters, "GetSceneGraphCounters");
			load(ReloadShaders, "ReloadShaders");
			load(UpdateFeatureData, "UpdateFeatureData");
			load(GetRRInput, "GetRRInput");
			return true;
		}
	};
}
