#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

namespace cs::engine
{
	struct WorldCameraRecord;
}

namespace cs::render::temporal
{
	enum class FailureDomain : std::uint8_t
	{
		kNone,
		kConfiguration,
		kEngine,
		kSuperResolution,
		kFrameGeneration,
		kStreamline,
		kTransport,
		kPresentation
	};

	enum class ProviderResultCode : std::uint8_t
	{
		kSuccess,
		kUnavailable,
		kSkipped,
		kFailure
	};

	enum class ProviderWorkState : std::uint8_t
	{
		kNone,
		kRecorded,
		kSubmitted
	};

	struct ProviderResult
	{
		ProviderResultCode code = ProviderResultCode::kFailure;
		std::int64_t sdkResult = 0;
		HRESULT hresult = S_OK;
		std::string message;
		FailureDomain failureDomain = FailureDomain::kNone;
		ProviderWorkState workState = ProviderWorkState::kNone;
		// The D3D11 context must wait on this fence value before reading the output.
		std::uint64_t outputFence = 0;
		bool publicationOutputReady = false;

		[[nodiscard]] static ProviderResult Ok()
		{
			return { .code = ProviderResultCode::kSuccess };
		}

		[[nodiscard]] static ProviderResult Fail(
			std::string a_message, FailureDomain a_domain,
			std::int64_t a_sdkResult = 0)
		{
			return { .code = ProviderResultCode::kFailure,
				.sdkResult = a_sdkResult,
				.message = std::move(a_message),
				.failureDomain = a_domain };
		}

		[[nodiscard]] static ProviderResult FailHresult(
			std::string a_message, FailureDomain a_domain, HRESULT a_result)
		{
			auto failure = Fail(std::move(a_message), a_domain);
			failure.hresult = a_result;
			return failure;
		}

		[[nodiscard]] bool Succeeded() const noexcept
		{
			return code == ProviderResultCode::kSuccess;
		}

		[[nodiscard]] bool CanPublishOutput() const noexcept
		{
			return Succeeded() && workState == ProviderWorkState::kSubmitted &&
			       outputFence != 0;
		}
	};

	enum class ColorRange : std::uint8_t
	{
		kUnknown,
		kFull
	};

	enum class TransferFunction : std::uint8_t
	{
		kUnknown,
		kLinear,
		kGamma22,
		kSRGB,
		kPQ
	};

	enum class ColorPrimaries : std::uint8_t
	{
		kUnspecified,
		kBT2020
	};

	enum class ColorStage : std::uint8_t
	{
		kUnknown,
		kPreTonemap,
		kPostTonemapLut
	};

	enum class AlphaMode : std::uint8_t
	{
		kUnknown,
		kIgnored,
		kStraight,
		kPremultiplied
	};

	enum class ExposureMode : std::uint8_t
	{
		kUnknown,
		kAutomatic,
		kExplicit
	};

	struct ColorContract
	{
		DXGI_FORMAT resourceFormat = DXGI_FORMAT_UNKNOWN;
		DXGI_FORMAT viewFormat = DXGI_FORMAT_UNKNOWN;
		ColorRange range = ColorRange::kUnknown;
		TransferFunction transfer = TransferFunction::kUnknown;
		ColorPrimaries primaries = ColorPrimaries::kUnspecified;
		ColorStage stage = ColorStage::kUnknown;
		AlphaMode alpha = AlphaMode::kUnknown;
		ExposureMode exposure = ExposureMode::kUnknown;
		float exposureValue = 1.0f;
		float preExposure = 1.0f;
	};

	[[nodiscard]] inline bool
	IsFo4PostTonemapSdr(const ColorContract& a_color) noexcept
	{
		return a_color.resourceFormat == DXGI_FORMAT_R8G8B8A8_UNORM &&
		       a_color.range == ColorRange::kFull &&
		       a_color.transfer == TransferFunction::kGamma22 &&
		       a_color.primaries == ColorPrimaries::kUnspecified &&
		       a_color.stage == ColorStage::kPostTonemapLut &&
		       a_color.alpha == AlphaMode::kIgnored &&
		       a_color.exposure == ExposureMode::kAutomatic;
	}

	// The HDR10 present container: PQ/BT.2020 packed in R10G10B10A2.
	[[nodiscard]] inline bool
	IsHdr10PostTonemap(const ColorContract& a_color) noexcept
	{
		return a_color.resourceFormat == DXGI_FORMAT_R10G10B10A2_UNORM &&
		       a_color.range == ColorRange::kFull &&
		       a_color.transfer == TransferFunction::kPQ &&
		       a_color.primaries == ColorPrimaries::kBT2020 &&
		       a_color.stage == ColorStage::kPostTonemapLut &&
		       a_color.alpha == AlphaMode::kIgnored &&
		       a_color.exposure == ExposureMode::kAutomatic;
	}

	// The R10 present container with HDR output off: gamma 2.2 in R10G10B10A2.
	[[nodiscard]] inline bool
	IsGamma22ContainerPostTonemap(const ColorContract& a_color) noexcept
	{
		return a_color.resourceFormat == DXGI_FORMAT_R10G10B10A2_UNORM &&
		       a_color.range == ColorRange::kFull &&
		       a_color.transfer == TransferFunction::kGamma22 &&
		       a_color.primaries == ColorPrimaries::kUnspecified &&
		       a_color.stage == ColorStage::kPostTonemapLut &&
		       a_color.alpha == AlphaMode::kIgnored &&
		       a_color.exposure == ExposureMode::kAutomatic;
	}

	// Either encoding of the R10 present container.
	[[nodiscard]] inline bool
	IsContainerPostTonemap(const ColorContract& a_color) noexcept
	{
		return IsHdr10PostTonemap(a_color) || IsGamma22ContainerPostTonemap(a_color);
	}

	inline constexpr ColorContract kFo4PostTonemapSdrContract{
		.resourceFormat = DXGI_FORMAT_R8G8B8A8_UNORM,
		.viewFormat = DXGI_FORMAT_R8G8B8A8_UNORM,
		.range = ColorRange::kFull,
		.transfer = TransferFunction::kGamma22,
		.primaries = ColorPrimaries::kUnspecified,
		.stage = ColorStage::kPostTonemapLut,
		.alpha = AlphaMode::kIgnored,
		.exposure = ExposureMode::kAutomatic
	};

	inline constexpr ColorContract kHdr10PostTonemapContract{
		.resourceFormat = DXGI_FORMAT_R10G10B10A2_UNORM,
		.viewFormat = DXGI_FORMAT_R10G10B10A2_UNORM,
		.range = ColorRange::kFull,
		.transfer = TransferFunction::kPQ,
		.primaries = ColorPrimaries::kBT2020,
		.stage = ColorStage::kPostTonemapLut,
		.alpha = AlphaMode::kIgnored,
		.exposure = ExposureMode::kAutomatic
	};

	inline constexpr ColorContract kGamma22ContainerPostTonemapContract{
		.resourceFormat = DXGI_FORMAT_R10G10B10A2_UNORM,
		.viewFormat = DXGI_FORMAT_R10G10B10A2_UNORM,
		.range = ColorRange::kFull,
		.transfer = TransferFunction::kGamma22,
		.primaries = ColorPrimaries::kUnspecified,
		.stage = ColorStage::kPostTonemapLut,
		.alpha = AlphaMode::kIgnored,
		.exposure = ExposureMode::kAutomatic
	};

	// The R10 container's contract for the output encoding.
	[[nodiscard]] constexpr const ColorContract&
	ContainerContract(bool a_hdr) noexcept
	{
		return a_hdr ? kHdr10PostTonemapContract : kGamma22ContainerPostTonemapContract;
	}

	// FO4: kMain before the imagespace chain is linear scene radiance.
	[[nodiscard]] inline bool
	IsFo4PreTonemapLinear(const ColorContract& a_color) noexcept
	{
		return a_color.resourceFormat != DXGI_FORMAT_UNKNOWN &&
		       a_color.range == ColorRange::kFull &&
		       a_color.transfer == TransferFunction::kLinear &&
		       a_color.primaries == ColorPrimaries::kUnspecified &&
		       a_color.stage == ColorStage::kPreTonemap &&
		       a_color.alpha == AlphaMode::kIgnored &&
		       a_color.exposure == ExposureMode::kAutomatic;
	}

	struct D3D11GpuView
	{
		ID3D11Resource* resource = nullptr;
		ID3D11ShaderResourceView* srv = nullptr;
		ID3D11UnorderedAccessView* uav = nullptr;
		ID3D11RenderTargetView* rtv = nullptr;
		ID3D12Resource* alias12 = nullptr;
		D3D12_RESOURCE_STATES alias12State = D3D12_RESOURCE_STATE_COMMON;
	};

	struct D3D12GpuView
	{
		ID3D12Resource* resource = nullptr;
		D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
	};

	using GpuView = std::variant<std::monostate, D3D11GpuView, D3D12GpuView>;

	struct D3D11RecordingContext
	{
		ID3D11DeviceContext* context = nullptr;
	};

	struct D3D12RecordingContext
	{
		ID3D12GraphicsCommandList* commandList = nullptr;
		ID3D12CommandQueue* queue = nullptr;
		std::uint32_t slot = 0;
	};

	using RecordingContext =
		std::variant<D3D11RecordingContext, D3D12RecordingContext>;

	struct FrameGenerationCamera
	{
		float currentWorldToClip[16]{};
		float previousWorldToClip[16]{};
		float position[3]{};
		float previousPosition[3]{};
		float right[3]{};
		float up[3]{};
		float forward[3]{};
		float nearPlane = 0.0f;
		float farPlane = 1.0f;
		float verticalFov = 0.0f;
		float aspectRatio = 0.0f;
		std::uint32_t engineFrame = 0;
		bool valid = false;
	};

	[[nodiscard]] FrameGenerationCamera
	BuildFrameGenerationCamera(const std::optional<engine::WorldCameraRecord>& a_snapshot,
		std::uint32_t a_outputWidth,
		std::uint32_t a_outputHeight) noexcept;

	struct SuperResolutionInitContext
	{
		std::variant<ID3D11Device*, ID3D12Device*> device;
		std::uint32_t maxRenderWidth = 0;
		std::uint32_t maxRenderHeight = 0;
		std::uint32_t outputWidth = 0;
		std::uint32_t outputHeight = 0;
	};

	struct SuperResolutionSizeRequest
	{
		std::uint32_t outputWidth = 0;
		std::uint32_t outputHeight = 0;
		std::uint32_t qualityMode = 0;

		[[nodiscard]] bool
		operator==(const SuperResolutionSizeRequest&) const noexcept = default;
	};

	struct SuperResolutionSizeResult
	{
		ProviderResult result;
		std::uint32_t renderWidth = 0;
		std::uint32_t renderHeight = 0;

		[[nodiscard]] bool Succeeded() const noexcept
		{
			return result.Succeeded() && renderWidth > 0 && renderHeight > 0;
		}
	};

	class SuperResolutionSizeCache
	{
	public:
		[[nodiscard]] const SuperResolutionSizeResult*
		Find(const SuperResolutionSizeRequest& a_request) const noexcept
		{
			return _valid && _request == a_request ? &_result : nullptr;
		}

		void Store(const SuperResolutionSizeRequest& a_request,
			const SuperResolutionSizeResult& a_result)
		{
			if (!a_result.Succeeded()) {
				return;
			}
			_request = a_request;
			_result = a_result;
			_valid = true;
		}

		void Clear() noexcept
		{
			_valid = false;
			_request = {};
			_result = {};
		}

	private:
		SuperResolutionSizeRequest _request;
		SuperResolutionSizeResult _result;
		bool _valid = false;
	};

	// All guides must share the bridge's native D3D12 device.
	struct RayReconstructionInputs
	{
		D3D12GpuView diffuseAlbedo;
		D3D12GpuView specularAlbedo;
		D3D12GpuView normalRoughness;
		D3D12GpuView specularHitDistance;

		[[nodiscard]] bool Valid() const noexcept
		{
			return diffuseAlbedo.resource && specularAlbedo.resource && normalRoughness.resource && specularHitDistance.resource;
		}
	};

	struct SuperResolutionRequest
	{
		RecordingContext recording;
		GpuView colorInput;
		GpuView privateOutput;
		GpuView publicationOutput;
		GpuView depth;
		GpuView motionVectors;
		GpuView reactiveMask;
		GpuView transparencyCompositionMask;
		std::uint32_t renderWidth = 0;
		std::uint32_t renderHeight = 0;
		std::uint32_t outputWidth = 0;
		std::uint32_t outputHeight = 0;
		std::uint32_t qualityMode = 0;
		std::uint32_t providerPreset = 0;
		std::uint64_t realFrame = 0;
		std::uint32_t engineFrame = 0;
		float jitterX = 0.0f;
		float jitterY = 0.0f;
		float sharpness = 0.0f;
		float postProcessSharpness = 0.0f;
		float frameTimeMilliseconds = 0.0f;
		bool resetHistory = false;
		bool postProcessSharpening = false;
		ColorContract color;
		FrameGenerationCamera camera;
		RayReconstructionInputs rayReconstruction;
		std::uint32_t rayReconstructionPreset = 0;
	};

	[[nodiscard]] inline const D3D12GpuView*
	GetD3D12View(const GpuView& a_view) noexcept
	{
		return std::get_if<D3D12GpuView>(&a_view);
	}

	class ISuperResolutionProvider
	{
	public:
		virtual ~ISuperResolutionProvider() = default;
		[[nodiscard]] virtual const char* Name() const noexcept = 0;
		[[nodiscard]] virtual ProviderResult
		Initialize(const SuperResolutionInitContext& a_context) = 0;
		[[nodiscard]] virtual SuperResolutionSizeResult
		QueryRenderSize(const SuperResolutionSizeRequest& a_request) = 0;
		[[nodiscard]] virtual ProviderResult
		Record(const SuperResolutionRequest& a_request) = 0;
		// True when the request cannot reuse the live resources.
		[[nodiscard]] virtual bool
		NeedsRetirement(const SuperResolutionRequest& a_request) const noexcept = 0;
		[[nodiscard]] virtual ProviderResult DestroyAfterDrain() noexcept = 0;
	};

	enum class LatencyMarker : std::uint8_t
	{
		kInputSample,
		kSimulationStart,
		kSimulationEnd,
		kRenderSubmitStart,
		kRenderSubmitEnd,
		kPresentStart,
		kPresentEnd
	};

	enum class LatencyMode : std::uint8_t
	{
		kOff,
		kLowLatency,
		kBoost
	};

	struct LatencyOptions
	{
		LatencyMode mode = LatencyMode::kOff;
		std::uint32_t frameLimitUs = 0;
		bool useMarkers = false;

		auto operator<=>(const LatencyOptions&) const = default;
	};

	enum class LatencyUnavailableReason : std::uint8_t
	{
		kNone,
		kUnsupportedAdapter,
		kPresentationFailed,
		kInitializeFailed,
		kUpdateFailing
	};

	struct LatencyDiagnostics
	{
		bool available = false;
		bool lowLatencyAvailable = false;
		bool latencyReportAvailable = false;
		bool markersAvailable = false;
		bool frameTypeTagging = false;
		LatencyUnavailableReason unavailableReason = LatencyUnavailableReason::kNone;
		LatencyOptions effective;
		std::int32_t initializeResult = 0;
		std::int32_t lastCallResult = 0;
		std::uint64_t markersDelivered = 0;
		std::uint64_t sleepCalls = 0;
		std::uint64_t sleepFailures = 0;
		std::uint64_t markerFailures = 0;
		// Pauses for frames presented outside the main loop.
		std::uint64_t pauses = 0;
		std::uint64_t reportFrame = 0;
		std::uint64_t simulationToPresentUs = 0;
		std::uint32_t gpuFrameTimeUs = 0;
	};

	enum class DeviceApi : std::uint8_t
	{
		kNone,
		kD3D11,
		kD3D12
	};

	// The native device and swap chain that a latency backend may talk to.
	struct PresentationBinding
	{
		// The device that presents; api says which interface it is.
		IUnknown* device = nullptr;
		DeviceApi api = DeviceApi::kNone;
		std::uint32_t adapterVendorId = 0;
		IDXGISwapChain* swapChain = nullptr;
		// A frame-generation provider currently owns presentation.
		bool frameGenerationPresentation = false;

		[[nodiscard]] ID3D11Device* D3D11Device() const noexcept
		{
			return api == DeviceApi::kD3D11 ? static_cast<ID3D11Device*>(device) : nullptr;
		}
	};

	// Latency belongs to the device, not the presentation path.
	class ILatencyProvider
	{
	public:
		virtual ~ILatencyProvider() = default;

		// Same-device rebinds only swap the swap chain (null while rebuilt).
		virtual void BindPresentation(const PresentationBinding&) noexcept {}
		// Only after the swap chain and any presenter thread are gone.
		virtual void UnbindPresentation() noexcept {}
		// Stops driver calls without releasing anything.
		virtual void QuarantinePresentation() noexcept {}

		// Frames outside the main loop stop pacing; the next Sleep resumes.
		virtual void Pause() noexcept {}

		[[nodiscard]] virtual ProviderResult Configure(const LatencyOptions& a_options) = 0;
		[[nodiscard]] virtual ProviderResult Sleep(std::uint32_t a_frame) = 0;
		[[nodiscard]] virtual ProviderResult
		SetLatencyMarker(LatencyMarker a_marker, std::uint32_t a_frame) = 0;
		[[nodiscard]] virtual LatencyDiagnostics GetLatencyDiagnostics() const noexcept = 0;
		[[nodiscard]] virtual bool IsAvailable() const noexcept = 0;
	};

	enum class FrameGenerationMode : std::uint8_t
	{
		kFixed,
		kDynamic
	};

	struct FrameGenerationConfiguration
	{
		FrameGenerationMode mode = FrameGenerationMode::kFixed;
		std::uint32_t fixedMultiplier = 2;
		float dynamicTargetFrameRate = 0.0f;

		auto operator<=>(const FrameGenerationConfiguration&) const = default;
	};

	enum class CapabilityAvailability : std::uint8_t
	{
		kUnknown,
		kUnsupported,
		kSupported
	};

	enum class FrameGenerationUnavailableReason : std::uint8_t
	{
		kUnknown,
		kHardwareSchedulingOff,
		kWindowsOutOfDate,
		kDriverOutOfDate,
		kUnsupportedAdapter
	};

	struct FrameGenerationCapabilities
	{
		CapabilityAvailability availability = CapabilityAvailability::kUnknown;
		FrameGenerationUnavailableReason unavailableReason = FrameGenerationUnavailableReason::kUnknown;
		bool configurationKnown = false;
		bool configurationQueryFailed = false;
		std::uint32_t maxGeneratedFrames = 0;
		bool dynamicModeSupported = false;
		bool vsyncSupportAvailable = false;
		bool vsyncEnabled = false;
		bool hardwareSchedulingRequired = false;
		std::uint32_t detectedDriverMajor = 0;
		std::uint32_t detectedDriverMinor = 0;
		std::uint32_t detectedDriverBuild = 0;
		std::uint32_t requiredDriverMajor = 0;
		std::uint32_t requiredDriverMinor = 0;
		std::uint32_t requiredDriverBuild = 0;
		std::uint64_t deviceGeneration = 0;
		std::uint64_t displayGeneration = 0;
		std::uint64_t sampledDeviceGeneration = 0;
		std::uint64_t sampledDisplayGeneration = 0;
		std::uint32_t providerStatus = 0;

		[[nodiscard]] bool IsCurrent() const noexcept
		{
			return configurationKnown && !configurationQueryFailed &&
			       sampledDeviceGeneration == deviceGeneration &&
			       sampledDisplayGeneration == displayGeneration;
		}
	};

	struct FidelityFXAlgorithmCapability
	{
		CapabilityAvailability availability =
			CapabilityAvailability::kUnknown;
		std::uint32_t unavailableReason = 0;
		std::uint32_t versionMajor = 0;
		std::uint32_t versionMinor = 0;
		std::uint32_t versionPatch = 0;
		std::uint32_t transportVersionMajor = 0;
		std::uint32_t transportVersionMinor = 0;
		std::uint32_t transportVersionPatch = 0;
		bool windows11OrGreater = false;
		std::uint32_t shaderModelMajor = 0;
		std::uint32_t shaderModelMinor = 0;
		std::uint32_t d3d12RuntimeSource = 0;
		std::uint32_t d3d12CoreVersionMajor = 0;
		std::uint32_t d3d12CoreVersionMinor = 0;
		std::uint32_t d3d12CoreVersionPatch = 0;
		std::uint32_t d3d12CoreVersionRevision = 0;
		std::uint32_t requestedD3D12SDKVersion = 0;

		[[nodiscard]] bool IsAvailable() const noexcept
		{
			return availability == CapabilityAvailability::kSupported;
		}

		// Publishes every field under a_prefix; transport adds the swapchain version.
		template <class Sink>
		void CollectTelemetry(Sink& a_sink, std::string_view a_prefix, bool a_transport) const
		{
			const auto key = [&](std::string_view a_name) { return std::string(a_prefix).append(a_name); };
			a_sink.Field(key("capability"), static_cast<std::uint8_t>(availability))
				.Field(key("unavailable_reason"), unavailableReason)
				.Field(key("provider_version_major"), versionMajor)
				.Field(key("provider_version_minor"), versionMinor)
				.Field(key("provider_version_patch"), versionPatch);
			if (a_transport) {
				a_sink.Field(key("swapchain_version_major"), transportVersionMajor)
					.Field(key("swapchain_version_minor"), transportVersionMinor)
					.Field(key("swapchain_version_patch"), transportVersionPatch);
			}
			a_sink.Field(key("windows_11_or_greater"), windows11OrGreater)
				.Field(key("shader_model_major"), shaderModelMajor)
				.Field(key("shader_model_minor"), shaderModelMinor)
				.Field(key("d3d12_runtime_source"), d3d12RuntimeSource)
				.Field(key("d3d12_core_version_major"), d3d12CoreVersionMajor)
				.Field(key("d3d12_core_version_minor"), d3d12CoreVersionMinor)
				.Field(key("d3d12_core_version_patch"), d3d12CoreVersionPatch)
				.Field(key("d3d12_core_version_revision"), d3d12CoreVersionRevision)
				.Field(key("requested_d3d12_sdk_version"), requestedD3D12SDKVersion);
		}
	};

	struct FidelityFXCapabilities
	{
		FidelityFXAlgorithmCapability fsr4SuperResolution;
		FidelityFXAlgorithmCapability fsr4FrameGeneration;
	};

	struct PresentationCreateContext
	{
		IDXGIAdapter* adapter = nullptr;
		ID3D12Device* device = nullptr;
		ID3D12CommandQueue* queue = nullptr;
		IDXGIFactory4* factory = nullptr;
		HWND window = nullptr;
		DXGI_SWAP_CHAIN_DESC1* description = nullptr;
	};

	struct FrameGenerationRequest
	{
		D3D12RecordingContext recording;
		D3D12GpuView depth;
		D3D12GpuView motionVectors;
		// Null when the interface is interpolated with the scene.
		D3D12GpuView hudlessColor;
		std::uint64_t realFrame = 0;
		std::uint32_t renderWidth = 0;
		std::uint32_t renderHeight = 0;
		std::uint32_t outputWidth = 0;
		std::uint32_t outputHeight = 0;
		float jitterX = 0.0f;
		float jitterY = 0.0f;
		float frameTimeMilliseconds = 0.0f;
		// Display peak for HDR contracts; zero otherwise.
		float peakLuminanceNits = 0.0f;
		bool enabled = false;
		bool resetHistory = false;
		// Fixed at capture; tells the presenter to pass no HUD-less frame.
		bool interpolateUi = false;
		FrameGenerationConfiguration configuration;
		ColorContract color;
		FrameGenerationCamera camera;
	};

	struct GpuCompletionDependency
	{
		winrt::com_ptr<ID3D12Fence> fence;
		std::uint64_t value = 0;
		// Provider reads are ordered before later submissions on this exact queue.
		winrt::com_ptr<ID3D12CommandQueue> orderedQueue;

		[[nodiscard]] bool IsValid() const noexcept
		{
			return orderedQueue ? !fence && value == 0 : fence && value != 0;
		}
	};

	// What a present reported back; empty when nothing was observed.
	struct PresentStatus
	{
		ProviderResult result{ .code = ProviderResultCode::kSuccess };
		std::optional<std::uint32_t> generatedFrames;
		std::optional<std::uint32_t> presentedFrames;
		// When the provider's reads of the presented frame's inputs finish.
		std::optional<GpuCompletionDependency> inputCompletion;
	};

	// Pause never frees; DestroyAfterDrain does, after a drain.
	class IFrameGenerationProvider
	{
	public:
		virtual ~IFrameGenerationProvider() = default;
		[[nodiscard]] virtual const char* Name() const noexcept = 0;
		// Creates the swap chain with the provider's presentation hooks armed.
		[[nodiscard]] virtual ProviderResult
		CreatePresentation(const PresentationCreateContext& a_context,
			IDXGISwapChain4** a_swapChain) = 0;
		// Releases the chain, then disarms the hooks.
		[[nodiscard]] virtual ProviderResult
		ReleasePresentation(winrt::com_ptr<IDXGISwapChain4>& a_swapChain) noexcept = 0;
		[[nodiscard]] virtual ProviderResult
		CreateDisplayResources(std::uint32_t a_width, std::uint32_t a_height,
			const ColorContract& a_color, std::uint32_t a_bufferCount) = 0;
		[[nodiscard]] virtual ProviderResult
		PrepareFrame(const FrameGenerationRequest& a_request) = 0;
		// Stops generating and invalidates input tags; the SDK stays resident.
		[[nodiscard]] virtual ProviderResult Pause() = 0;
		// Called for every present; collects only while generating.
		[[nodiscard]] virtual PresentStatus
		CollectPresentStatus(UINT a_presentFlags,
			HRESULT a_presentResult) = 0;
		[[nodiscard]] virtual ProviderResult DestroyAfterDrain() noexcept = 0;
		[[nodiscard]] virtual ProviderResult ValidateConfiguration(
			const FrameGenerationConfiguration&) const
		{
			return { .code = ProviderResultCode::kSuccess };
		}
		[[nodiscard]] virtual bool IsAvailable() const noexcept
		{
			return true;
		}
		[[nodiscard]] virtual bool IsReady() const noexcept = 0;
	};
}  // namespace cs::render::temporal
