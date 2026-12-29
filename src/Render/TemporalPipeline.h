#pragma once

#include "Render/FailurePolicy.h"
#include "Render/FrameGenerationCpuTiming.h"
#include "Render/FrameGenerationOrchestration.h"
#include "Render/FrameState.h"
#include "Render/HdrCompose.h"
#include "Render/LatencyRouter.h"
#include "Render/SwapChainHook.h"
#include "Render/TemporalPipelineState.h"
#include "Render/TemporalProvider.h"

#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct IDXGIAdapter;
struct ID3D11Device;
struct ID3D11ShaderResourceView;
struct ID3D11Texture2D;
struct ID3D11UnorderedAccessView;

namespace cs::buffer
{
	class Texture2D;
}

namespace cs::render
{
	class TemporalRenderer;

	enum class TemporalCreationState : std::uint8_t
	{
		kUnregistered,
		kRegistered,
		kFrozen,
		kCreating,
		kNative,
		kProxy,
		kFailed
	};

	enum class TemporalTraceEvent : std::uint8_t
	{
		kInputPacket,
		kPresentPrepared,
		kPresentTest,
		kPresentRetry,
		kPresentOccluded,
		kPresentAccepted,
		kPresentFailed
	};

	struct TemporalTraceEntry
	{
		std::uint64_t sequence = 0;
		std::uint64_t realFrame = 0;
		std::uint64_t engineFrame = 0;
		std::uint32_t slot = 0;
		TemporalTraceEvent event = TemporalTraceEvent::kInputPacket;
		HRESULT result = S_OK;
	};

	struct TemporalPipelineStatus
	{
		temporal::RequestedTopology requested;
		temporal::EffectiveConfiguration effective;
		temporal::PendingRestart pending;
		temporal::SessionTopology session;
		temporal::DisplayState display;
		temporal::FailureDomain failureDomain = temporal::FailureDomain::kNone;
		TemporalCreationState creationState = TemporalCreationState::kUnregistered;
		bool requestFrozen = false;
		bool d3d11Ready = false;
		bool latencyHooksInstalled = false;
		bool latencySdkActive = false;
		// The selected backend's diagnostics, or the reason none is usable.
		temporal::LatencyDiagnostics latency;
		temporal::LatencyBackend latencyBackend = temporal::LatencyBackend::kNone;
		std::vector<temporal::LatencyBackendStatus> latencyBackends;
		temporal::LatencyPhase latencyPhase = temporal::LatencyPhase::kIdle;
		// The display's rate at launch; zero when Windows did not report one.
		double refreshRate = 0.0;
		// The limit on real frames; zero when none applies.
		std::uint32_t frameLimitUs = 0;
		bool frameLimitedByTimer = false;
		temporal::FramePhase framePhase = temporal::FramePhase::kIdle;
		std::uint64_t realFrame = 0;
		std::uint64_t engineFrame = 0;
		std::uint32_t frameSlot = 0;
		std::uint32_t presentAttempts = 0;
		std::uint64_t superResolutionResetRequested = 0;
		std::uint64_t superResolutionResetConsumed = 0;
		std::uint64_t frameGenerationResetRequested = 0;
		std::uint64_t frameGenerationResetConsumed = 0;
		std::uint64_t traceSequence = 0;
		std::uint32_t traceEntryCount = 0;
		bool transitionInFlight = false;
		std::string failure;
	};

	// FrameGeneration::GetDebugViews() order.
	enum class FrameGenerationDebugResource : std::uint8_t
	{
		kHudless,
		kFinal,
		kDepth,
		kMotion,
		kOff = 255
	};

	struct FrameGenerationDiagnostics
	{
		bool ready = false;
		bool active = false;
		bool inputsCaptured = false;
		bool hudlessPending = false;
		temporal::ColorContract inputColor = temporal::kFo4PostTonemapSdrContract;
		bool alphaConditioned = false;
		std::uint64_t conditionedCaptures = 0;
		std::uint64_t rawCaptures = 0;
		std::uint64_t dispatches = 0;
		std::uint64_t generatedFrames = 0;
		bool generatedFrameCountAvailable = false;
		std::uint64_t providerPresentedFrames = 0;
		bool providerPresentedFrameCountAvailable = false;
		temporal::FrameGenerationCapabilities capabilities;
		std::uint64_t failures = 0;
		bool cameraValid = false;
		std::int64_t cameraFrameDelta = 0;
		double cameraFovDegrees = 0.0;
		FrameGenerationCpuTimingCollector<>::Snapshot cpuTiming;
	};

	struct FrameGenerationDebugTexture
	{
		ID3D11ShaderResourceView* srv = nullptr;
		std::uint32_t width = 0;
		std::uint32_t height = 0;
	};

	class TemporalPipeline : private ISwapChainCreateHandler
	{
	public:
		struct FrameGenerationCaptureResources
		{
			bool ready = false;
			struct Texture
			{
				ID3D11Texture2D* resource = nullptr;
				ID3D11ShaderResourceView* srv = nullptr;
				ID3D11UnorderedAccessView* uav = nullptr;
			};
			Texture motion;
			Texture depth;
			Texture hudlessColor;
			// The HDR container's HUD-less input is encoded, not copied.
			bool hdrContainer = false;
			bool interpolateUi = false;
			std::uint32_t width = 0;
			std::uint32_t height = 0;
			std::uint32_t frameSlot = 0;
		};

		static TemporalPipeline& Get();

		void RegisterCreationRouter();
		void FreezeRequest();
		void OnDataLoaded();
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device);
		void SubmitLiveConfiguration();
		void SetDetailedTracing(bool a_enabled) noexcept;
		[[nodiscard]] bool DetailedTracingEnabled() const noexcept;
		void BeginMainLoopFrame() noexcept;
		void BeginSimulation() noexcept;
		void EndSimulationAndBeginRenderSubmit() noexcept;
		void RecordSyncInterval(UINT a_syncInterval) noexcept;
		void BeginPresentAttempt(UINT a_flags) noexcept;
		void EndPresentAttempt(UINT a_flags, HRESULT a_result) noexcept;
		[[nodiscard]] std::uint64_t CurrentRealFrame() const noexcept;
		// Records why a frame or feature failed; nothing is switched off.
		void PostFailure(temporal::FailureDomain a_domain,
			std::string a_message) noexcept;
		// Switches the affected processing off until restart.
		void Quarantine(temporal::FailureDomain a_domain,
			std::string a_message) noexcept;
		void FailSuperResolutionToNative(std::string reason) noexcept;
		void OnDisplayResized(std::uint32_t a_width,
			std::uint32_t a_height) noexcept;
		void RequestSuperResolutionReset() noexcept;
		[[nodiscard]] temporal::FailurePolicy& SuperResolutionPolicy() noexcept;
		[[nodiscard]] bool ClaimWorldFrame(std::uint64_t a_engineFrame) noexcept;
		void SkipWorldFrame() noexcept;
		void RequestFrameGenerationReset() noexcept;
		void SetFrameGenerationInterrupted(bool a_interrupted) noexcept;
		[[nodiscard]] bool SuperResolutionResetPending() const noexcept;
		[[nodiscard]] bool FrameGenerationResetPending() const noexcept;
		[[nodiscard]] bool ArmFrameGenerationReset() noexcept;
		void ConsumeSuperResolutionReset(bool a_completed) noexcept;
		void FreezeFrameConstants(
			std::uint32_t a_slot,
			const temporal::FrameGenerationRequest& a_request) noexcept;
		[[nodiscard]] bool ApplyFrozenFrameConstants(
			temporal::SuperResolutionRequest& a_request) const noexcept;
		bool RecordInputPacket(std::uint64_t a_engineFrame,
			Extent a_renderExtent,
			Extent a_outputExtent,
			std::uint32_t a_slot) noexcept;
		bool PreparePresent(std::uint32_t a_slot) noexcept;
		void SetFrameGenerationPrepared(std::uint32_t a_slot,
			bool a_prepared) noexcept;
		void RecordPresentAttempt(std::uint32_t a_slot, UINT a_flags,
			HRESULT a_result) noexcept;
		void RecordGeneratedFrames(std::optional<std::uint32_t> a_count) noexcept;
		void RecordPresentedFrames(std::optional<std::uint32_t> a_count) noexcept;
		[[nodiscard]] FrameGenerationCpuTimingCollector<>::Scope
		MeasureFrameGenerationCpuPhase(FrameGenerationCpuPhase a_phase) noexcept;
		void RecordFrameGenerationFrameTimeInput(float a_milliseconds) noexcept;

		[[nodiscard]] TemporalPipelineStatus GetStatus() const;
		TemporalRenderer& Renderer() noexcept;
		[[nodiscard]] temporal::EffectiveConfiguration
		GetEffectiveConfiguration() const;
		// DLSS guides must use the native device beneath Streamline.
		[[nodiscard]] ID3D12Device* GetSharedD3D12Device() const noexcept;
		// The facade sits between the engine and whichever presenter is behind it.
		[[nodiscard]] bool IsFrameGenerationProxyActive() const noexcept;
		// The D3D12 presenter carries the session, so FG inputs can be captured.
		[[nodiscard]] bool IsFrameGenerationPresenterActive() const noexcept;
		// True while the presenter carries the HDR container; never in fullscreen.
		[[nodiscard]] bool IsHdrContainerActive() const noexcept;
		// Runs the presenter's HDR compose into a_output; false unless the container is active.
		[[nodiscard]] bool ComposeToTarget(ID3D11ShaderResourceView& a_frame, ID3D11UnorderedAccessView& a_output,
			UINT a_width, UINT a_height, const hdr::OutputSettings& a_settings) noexcept;
		// The proxy, before the UI draws, in the encoding the presented frame gets.
		[[nodiscard]] bool EncodeHudless(ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height) noexcept;
		// The one gate for a frame: presenter, readiness, enablement and menus.
		[[nodiscard]] bool CanGenerateFrame(const FrameState& a_frame) const noexcept;
		[[nodiscard]] FrameGenerationDiagnostics
		GetFrameGenerationDiagnostics(
			bool a_includeLiveEngineState = true) const noexcept;
		[[nodiscard]] temporal::FrameGenerationCapabilities
		GetFrameGenerationCapabilities() const noexcept;
		// Static lifetime: the host owns it.
		[[nodiscard]] const temporal::PresentInputRetirementDiagnostics&
		GetInputRetirementDiagnostics() const noexcept;
		[[nodiscard]] temporal::FidelityFXCapabilities
		GetFidelityFXCapabilities() const noexcept;
		[[nodiscard]] FrameGenerationCaptureResources
		GetFrameGenerationCaptureResources() const noexcept;
		[[nodiscard]] bool AcquireFrameGenerationInputWrite() noexcept;
		[[nodiscard]] bool ReShadeEffectsEnabled() noexcept;
		// Under HDR output ReShade gets the color as scRGB at paper white.
		void RenderReShadeEffects(ID3D11DeviceContext& a_context,
			ID3D11Resource& a_color, ID3D11ShaderResourceView* a_depth) noexcept;
		void AbandonFrameGenerationFrames() noexcept;
		void FailFrameGenerationFrame(const char* a_reason) noexcept;
		void ResetFrameGenerationCaptureDiagnostics() noexcept;
		void RecordFrameGenerationCapture(bool a_alphaConditioned) noexcept;
		void SetHudlessCapturePending(bool a_pending) noexcept;
		void RecordFrameGenerationDispatch() noexcept;
		void RecordFrameGenerationFailure() noexcept;
		[[nodiscard]] temporal::ProviderResult
		EvaluateSuperResolution(temporal::SuperResolutionMethod a_method,
			const temporal::SuperResolutionRequest& a_request);
		// Orders D3D11 after the D3D12 upscale; false means quarantined.
		[[nodiscard]] bool WaitForSuperResolutionOutput(
			std::uint64_t a_fence) noexcept;
		[[nodiscard]] temporal::SuperResolutionSizeResult
		QuerySuperResolutionRenderSize(
			temporal::SuperResolutionMethod a_method,
			const temporal::SuperResolutionSizeRequest& a_request);
		[[nodiscard]] bool IsSuperResolutionAdmitted(
			temporal::SuperResolutionMethod a_method) const noexcept;
		[[nodiscard]] std::unique_ptr<cs::buffer::Texture2D>
		CreateSuperResolutionTexture(
			const D3D11_TEXTURE2D_DESC& a_desc,
			std::string_view a_name);
		[[nodiscard]] temporal::ProviderResult DestroySuperResolutionResources(
			temporal::SuperResolutionMethod a_method) noexcept;
		[[nodiscard]] FrameGenerationDebugTexture GetFrameGenerationDebugTexture(
			FrameGenerationDebugResource a_resource) const noexcept;

	private:
		TemporalPipeline();
		~TemporalPipeline();
		TemporalPipeline(const TemporalPipeline&) = delete;
		TemporalPipeline& operator=(const TemporalPipeline&) = delete;

		void OnPreCreateDeviceAndSwapChain(DXGI_SWAP_CHAIN_DESC* a_desc) override;
		std::optional<HRESULT> OnReplacementCreateDeviceAndSwapChain(
			CreateDeviceAndSwapChainContext& a_context) override;
		void OnPostCreateDeviceAndSwapChain(IDXGIAdapter* a_adapter,
			ID3D11Device** a_device,
			IDXGISwapChain** a_swapChain) override;
		bool InstallLatencyHooks() noexcept;
		[[nodiscard]] bool OnMainLoopThread() const noexcept;
		[[nodiscard]] bool LatencyActive() const noexcept;
		void EmitLatencyMarkers(
			std::initializer_list<temporal::LatencyMarker> a_markers,
			std::uint64_t a_frame) noexcept;
		void ReportLatencyResult(const temporal::ProviderResult& a_result) noexcept;
		void ApplyPendingConfiguration();
		// Records the failure of one frame-generation frame.
		void PostFrameFailure(temporal::FailureDomain a_domain,
			std::string a_message) noexcept;
		void Report(temporal::FailureDomain a_domain, std::string a_message,
			bool a_quarantine, bool a_perFrame) noexcept;

		struct Impl;
		std::unique_ptr<Impl> _impl;
	};
}  // namespace cs::render
