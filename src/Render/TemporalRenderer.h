#pragma once

#include "DebugView.h"
#include "RE/I/ImageSpaceEffectTemporalAA.h"
#include "Render/SwapChainHook.h"
#include "Render/TemporalPipeline.h"
#include "Render/TemporalRenderSettings.h"
#include "Render/TemporalRenderSizing.h"
#include "Utils/CSBuffer.h"

#include "DynamicResolution.h"
#include "RCAS/RCAS.h"

#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <d3d11_4.h>
#include <winrt/base.h>

namespace cs::telemetry
{
	class Sink;
}

namespace cs::render
{
	// One selectable debug view's frozen snapshot, refreshed on request.
	class DebugSnapshotChannel
	{
	public:
		// Indexes the failure table in TemporalDiagnostics.cpp.
		enum class Failure : std::uint8_t
		{
			kNone,
			kNoDevice,
			kNoContext,
			kNoTexture,
			kUnsupportedFormat,
			kTextureCreationFailed,
			kViewCreationFailed
		};

		DebugSnapshotChannel(const char* a_textureName, const char* a_viewName, std::string_view a_logName) noexcept;

		// GetDebugViews() index plus one; zero is off.
		[[nodiscard]] std::uint32_t Selected() const noexcept { return _selected.load(std::memory_order_acquire); }
		[[nodiscard]] bool HasSelection() const noexcept { return Selected() != 0; }
		[[nodiscard]] bool Pending() const noexcept { return _request.Pending() != 0; }
		[[nodiscard]] std::uint64_t Revision() const noexcept { return _request.Revision(); }
		[[nodiscard]] Failure GetFailure() const noexcept { return _failure.load(std::memory_order_acquire); }
		// Frame boundary; a new selection drops the frozen copy.
		void Select(std::uint32_t a_view) noexcept;
		void Refresh() noexcept;
		// Drops the frozen copy and keeps the selection.
		void Invalidate() noexcept;
		void Fail(Failure a_failure) noexcept { _failure.store(a_failure, std::memory_order_release); }
		// Render thread; copies a_source if a_view is selected and pending.
		bool Capture(std::uint32_t a_view, ID3D11ShaderResourceView* a_source);
		bool Capture(std::uint32_t a_view, ID3D11Texture2D* a_source, const D3D11_SHADER_RESOURCE_VIEW_DESC& a_viewDesc);
		[[nodiscard]] FeatureDebugTexture Get(std::uint32_t a_view, std::string_view a_unavailableText) const;

	private:
		void ReleaseResources() noexcept;

		const char* _textureName;
		const char* _viewName;
		std::string_view _logName;
		DebugSnapshotRequest _request;
		std::atomic_uint32_t _selected{ 0 };
		winrt::com_ptr<ID3D11Texture2D> _texture;
		winrt::com_ptr<ID3D11ShaderResourceView> _view;
		D3D11_TEXTURE2D_DESC _sourceDesc{};
		std::uint32_t _capturedView = 0;
		std::atomic<Failure> _failure{ Failure::kNone };
		HRESULT _result = S_OK;
	};

	class TemporalRenderer
	{
	public:
		using Settings = temporal::UpscalingSettings;

		TemporalRenderer();
		static TemporalRenderer* GetSingleton();
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*);
		void ApplyConfiguration(const temporal::UpscalingSettings&, bool) noexcept;
		void CollectTelemetry(cs::telemetry::Sink&) const;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept;
		// Selected by Upscaling::GetDebugViews() index.
		DebugSnapshotChannel& SuperResolutionSnapshot() noexcept { return _superResolutionSnapshot; }
		// Selected by FrameGeneration::GetDebugViews() index.
		DebugSnapshotChannel& FrameGenerationSnapshot() noexcept { return _frameGenerationSnapshot; }
		[[nodiscard]] FeatureDebugTexture GetFrameGenerationDebugTexture(
			FrameGenerationDebugResource) const;
		// Captures the selected view when it is one of a_stage's resources.
		void CaptureFrameGenerationDebugSnapshot(std::initializer_list<FrameGenerationDebugResource> a_stage);
		void InstallTemporalHooks();
		void DisableEngineTAA();
		void ClearFrameGenerationCaptureState() noexcept;
		void QuarantineAfterException(const char* a_where) noexcept;
		// One record per world frame decides frame generation.
		[[nodiscard]] bool GeneratesThisFrame() noexcept;
		// Render thread only, after motion capture and before the pre-UI handoff.
		[[nodiscard]] bool HasPendingFrameGenerationInputs() const noexcept { return _hudlessCapturePending; }
		// Present takes the record once; captured inputs never made ready fail it.
		[[nodiscard]] bool TakeFrameGenerationFrame() noexcept;
		[[nodiscard]] std::pair<std::uint32_t, std::uint32_t> GetRenderSize() const noexcept;
		[[nodiscard]] float2 GetAppliedJitter() const noexcept { return jitter; }
		[[nodiscard]] float GetMipBias() const;
		// Passes writing an engine target that a render-resolution proxy may cache.
		void InvalidateProxy(RE::BSGraphics::RenderTargetID a_target) noexcept { dynamicResolution.InvalidateProxy(a_target); }
		std::pair<float, bool> GetReadiness() const noexcept
		{
			return { _renderSize.WidthRatio(), _resourcesReady.load(std::memory_order_acquire) };
		}

	private:
		enum class DebugView : std::uint8_t;

		float2 jitter = { 0, 0 };

		struct UpscalingDataCB
		{
			float2 trueSamplingDim;
			float2 jitter;
		};

		cs::buffer::ConstantBuffer* upscalingDataCB = nullptr;

		temporal::RenderSizeState _renderSize;
		struct ResourceConfiguration
		{
			temporal::SuperResolutionMethod method = temporal::SuperResolutionMethod::kTAA;
			Extent output;

			bool operator==(const ResourceConfiguration&) const noexcept = default;
		};
		std::optional<ResourceConfiguration> _resourceConfiguration;
		ResourceConfiguration GetResourceConfiguration(temporal::SuperResolutionMethod a_method) const noexcept;

		bool IsUpscalingActive() const;
		struct FrameGenerationFrame
		{
			std::uint64_t worldFrame = 0;
			bool generate = false;
			bool inputsCaptured = false;
			bool inputsReady = false;
		};
		// Built on first use in a world frame; callers hold _frameGenerationMutex.
		FrameGenerationFrame& CurrentFrameGenerationFrame() noexcept;
		void SetFrameGenerationInputsReady(bool a_ready) noexcept;
		temporal::SuperResolutionMethod GetUpscaleMethod() const;

		enum class RebuildReason : std::uint8_t
		{
			kFrame,
			kTargetsCreated,
			kResized
		};
		// Failure latches native rendering until the next render-target creation.
		bool RebuildSuperResolution(RebuildReason a_reason);
		bool CheckResources(temporal::SuperResolutionMethod a_upscalemethod);
		bool CreateUpscalingTextureResources(temporal::SuperResolutionMethod a_upscalemethod);
		void DestroyUpscalingTextureResources(temporal::SuperResolutionMethod a_upscalemethod);
		bool HasRequiredResources(temporal::SuperResolutionMethod a_upscalemethod) const noexcept;
		winrt::com_ptr<ID3D11ComputeShader> encodeTexturesCS[static_cast<std::size_t>(temporal::SuperResolutionMethod::kCount)];
		ID3D11ComputeShader* GetEncodeTexturesCS();
		winrt::com_ptr<ID3D11ComputeShader> reactiveMaskCS;
		ID3D11ComputeShader* GetReactiveMaskCS();
		winrt::com_ptr<ID3D11ComputeShader> sanitizeColorCS;
		ID3D11ComputeShader* GetSanitizeColorCS();

		winrt::com_ptr<ID3D11PixelShader> depthRefractionUpscalePS;
		ID3D11PixelShader* GetDepthRefractionUpscalePS();
		winrt::com_ptr<ID3D11PixelShader> chainInputsUpscalePS;
		ID3D11PixelShader* GetChainInputsUpscalePS();
		winrt::com_ptr<ID3D11PixelShader> aboveWaterStencilUpscalePS;
		ID3D11PixelShader* GetAboveWaterStencilUpscalePS();

		winrt::com_ptr<ID3D11VertexShader> upscaleVS;
		ID3D11VertexShader* GetUpscaleVS();
		winrt::com_ptr<ID3D11PixelShader> spatialFallbackPS;
		ID3D11PixelShader* GetSpatialFallbackPS();

		winrt::com_ptr<ID3D11DepthStencilState> upscaleDepthStencilState;
		winrt::com_ptr<ID3D11DepthStencilState> aboveWaterStencilState;
		winrt::com_ptr<ID3D11BlendState> upscaleBlendState;
		winrt::com_ptr<ID3D11RasterizerState> upscaleRasterizerState;

		void ConfigureTAA();
		void ConfigureUpscaling();
		void AdoptEngineJitter(const RE::BSGraphics::State& a_state);

		cs::buffer::Texture2D* reactiveMaskTexture = nullptr;
		cs::buffer::Texture2D* transparencyCompositionMaskTexture = nullptr;
		cs::buffer::Texture2D* motionVectorCopyTexture = nullptr;
		cs::buffer::Texture2D* superResolutionDepthTexture = nullptr;
		cs::buffer::Texture2D* upscalingTexture = nullptr;
		cs::buffer::Texture2D* sharpenerTexture = nullptr;
		cs::buffer::Texture2D* publicationTexture = nullptr;

		// FO4 creates neither the copyable refraction normals nor a full-size depth copy that upstream samples.
		std::unique_ptr<cs::buffer::Texture2D> refractionNormalsCopy;
		std::unique_ptr<cs::buffer::Texture2D> sceneDepthCopy;
		winrt::com_ptr<ID3D11ShaderResourceView> sceneStencilSRV;
		ID3D11ShaderResourceView* GetSceneStencilSRV();
		std::unique_ptr<cs::buffer::Texture2D> pipboyMaskCopy;
		std::unique_ptr<cs::buffer::Texture2D> vatsMaskFull;
		std::unique_ptr<cs::buffer::Texture2D> motionVectorSourceCopy;
		// Opaque-only kMain, copied at the post-sky boundary for FSR3's reactive mask.
		std::unique_ptr<cs::buffer::Texture2D> preAlphaSceneCopy;
		std::optional<std::uint64_t> _preAlphaSceneFrame;
		void CapturePreAlphaScene();
		void GenerateReactiveMask();
		static bool EnsureShaderReadableCopy(
			std::unique_ptr<cs::buffer::Texture2D>& a_copy,
			ID3D11ShaderResourceView* a_source,
			std::string_view a_name,
			bool a_renderTarget = false);

		features::RCAS rcas;

		// Pre-tonemap seam: FG capture, super resolution, full-extent chain inputs.
		void ResolveSceneBeforeImagespace();
		// Pre-UI seam: reShade effects and the HUD-less capture.
		void FinishPreUiSeam();
		void BeginRenderUI();
		void EndRenderUI();
		bool PerformUpscaling();
		bool CaptureInputColor(ID3D11DeviceContext* a_context, ID3D11Texture2D* a_sceneColor, std::uint32_t a_width, std::uint32_t a_height);
		ID3D11Buffer* UpdateUpscalingData(
			std::uint32_t a_width, std::uint32_t a_height, float2 a_jitter = {});
		void DispatchRenderSizeCompute(
			ID3D11DeviceContext* a_context,
			ID3D11ComputeShader* a_shader,
			std::span<ID3D11ShaderResourceView* const> a_views,
			ID3D11UnorderedAccessView* a_uav,
			std::uint32_t a_width,
			std::uint32_t a_height);
		bool PreflightExternalResolve(temporal::SuperResolutionMethod a_method);
		bool ApplySpatialFallback(
			ID3D11Texture2D* a_sceneColor,
			const D3D11_TEXTURE2D_DESC& a_sceneColorDesc,
			std::uint32_t a_sourceWidth,
			std::uint32_t a_sourceHeight);
		void ScheduleNativeSuperResolutionFallback() noexcept;
		// Full-extent copies of what the imagespace chain reads at plain UV.
		void UpscaleChainInputs();
		void UpscaleDepth(ID3D11DeviceContext* a_context);
		void UpscaleAboveWaterStencil(ID3D11DeviceContext* a_context, ID3D11DepthStencilView* a_depthDSV);
		void UpscaleMotionAndMasks(ID3D11DeviceContext* a_context);
		// kSkipped is transient: no provider work.
		temporal::ProviderResultCode Upscale();
		// The frame fell back; a run of them latches native TAA.
		void NoteSuperResolutionFailure() noexcept;

		void CaptureFrameGenerationInputs();
		void CaptureHUDLessColor();
		[[nodiscard]] bool CopyHUDLessColor(
			const TemporalPipeline::FrameGenerationCaptureResources& capture);
		void RenderReShadeEffects();
		void FinishPreUiScene(bool a_resolved, bool a_captureHudless);
		void InvalidateEngineDerivedResources();
		void RefreshEngineResources();

		void RestoreNativeFrameState();
		void RestoreNativeFrameStateOnce();

		void FinalizeQuarantineAtFrameBoundary() noexcept;
		void SetupResources();
		[[nodiscard]] FeatureDebugTexture GetSuperResolutionDebugTexture(
			DebugView a_view,
			std::string_view a_unavailableText) const;
		void CaptureSelectedDebugSnapshot();
		[[nodiscard]] temporal::ProviderResult PrepareRenderSize(
			RE::BSGraphics::State* a_state,
			temporal::SuperResolutionMethod a_method);
		void PublishDynamicResolution();
		void ReleaseRenderScale();

		features::DynamicResolution dynamicResolution;

		bool IsDrivingFrameState() const noexcept;
		bool IsDrivingVendorUpscaler() const;

		// Render_UI calls these registered callbacks before the resolve seam.
		template <class Tag, class... Args>
		struct UnscaledRenderCallback
		{
			using Callback = void (*)(Args...);
			static void Invoke(Args... a_args);
			static void thunk(Callback a_callback);
			static inline REL::Relocation<decltype(thunk)> func;
			static inline std::atomic<Callback> original{ nullptr };
		};

		// Pip-Boy targets are sampled as textures; full-frame ones join the scene.
		struct Interface3D_RenderPrepassesAndMenus
		{
			static void thunk(RE::Interface3D::Renderer* a_this);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct CompanionLocalMap_SetRenderFunc : UnscaledRenderCallback<CompanionLocalMap_SetRenderFunc>
		{};

		struct ImageSpaceEffectTemporalAA_IsActive
		{
			static bool thunk(RE::ImageSpaceEffectTemporalAA* a_this);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct BSImagespaceShaderFXAA_IsActive
		{
			static bool thunk(RE::ImageSpaceEffect* a_this);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DrawWorldBegin_SetDynamicViewport
		{
			static void thunk(RE::BSGraphics::RenderTargetManager* a_this, bool a_enabled);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct BSShaderRenderTargets_Create
		{
			static void thunk(void* a_this);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Main_UpdateDynamicResolution
		{
			static void thunk(
				RE::BSGraphics::RenderTargetManager* a_this,
				RE::NiPoint3* a_2,
				RE::NiPoint3* a_3,
				RE::NiPoint3* a_4,
				RE::NiPoint3* a_5);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Main_UpdateJitter
		{
			static void thunk(RE::BSGraphics::State* a_state);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DrawWorld_FirstPersonAlpha
		{
			static void thunk(RE::BSShaderAccumulator* a_accumulator);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DrawWorldRenderUI_RenderEffectRange
		{
			static void thunk(
				RE::BSGraphics::RenderTargetManager* a_this,
				std::uint32_t a_first,
				std::uint32_t a_last,
				std::uint32_t a_4,
				std::uint32_t a_5);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DeferredComposite_RenderPass
		{
			static void thunk(void* a_pass, std::uint32_t a_2, bool a_3);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DeferredCompositeSSLR_Begin
		{
			static void thunk(
				RE::BSGraphics::RenderTargetManager* a_this,
				std::int32_t a_slot,
				RE::BSGraphics::RenderTargetID a_logicalID,
				RE::BSGraphics::SetRenderTargetMode a_mode);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DeferredCompositeSSLR_AcquireBlurH
		{
			static void thunk(RE::BSGraphics::RenderTargetManager* a_this, RE::BSGraphics::RenderTargetID a_logicalID);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DeferredCompositeSSLR_ReleaseBlurH
		{
			static void thunk(RE::BSGraphics::RenderTargetManager* a_this, RE::BSGraphics::RenderTargetID a_logicalID);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct LensFlare_RenderLensFlare
		{
			static void thunk(RE::NiCamera* a_camera);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct LoadingMenu_UpdateTemporalData
		{
			static void thunk(RE::BSGraphics::State* a_state);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct RenderPreUI_DeferredPrePass
		{
			static void thunk(void* a_this);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct RenderPreUI_Forward
		{
			static void thunk(void* a_this);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Renderer_WindowSizeChanged
		{
			static void thunk(RE::BSGraphics::Renderer* a_this, std::uint32_t a_arg);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Renderer_ResetWindow
		{
			static void thunk(RE::BSGraphics::Renderer* a_this, std::uint32_t a_arg);
			static inline REL::Relocation<decltype(thunk)> func;
		};

		std::atomic_bool _resourcesReady{ false };
		// Set only on the render thread while WindowSizeChanged rebuilds targets.
		bool _windowSizeChanging = false;
		bool _windowRebuildDeferred = false;
		bool _windowRebuildHandled = false;
		std::atomic_bool _hooksInstalled{ false };
		std::atomic_bool _quarantined{ false };
		std::atomic_bool _quarantineCleanupPending{ false };
		std::atomic_bool _nativeSuperResolutionFallbackPending{ false };
		std::atomic_bool _spatialFallbackPreflightReady{ false };
		std::atomic_bool _resolveSeamSeen{ false };

		// GetDebugViews() order.
		enum class DebugView : std::uint8_t
		{
			kOff,
			kRenderSubrect,
			kProxy,
			kMotionVectors,
			kProviderOutput
		};
		DebugSnapshotChannel _superResolutionSnapshot{ "Upscaling/DebugSnapshot.Texture", "Upscaling/DebugSnapshot.SRV", "Upscaling debug snapshot" };
		DebugSnapshotChannel _frameGenerationSnapshot{ "FrameGeneration/DebugSnapshot.Texture", "FrameGeneration/DebugSnapshot.SRV", "Frame-generation debug snapshot" };
		std::atomic<float> _mipBias{ 0.0f };
		std::atomic_uint32_t _upscaleDispatches{ 0 };
		std::atomic_uint32_t _resetSubmissions{ 0 };
		std::mutex _frameGenerationMutex;
		FrameGenerationFrame _frameGeneration;
		std::atomic_uint32_t _providerFailures{ 0 };
		std::atomic_uint32_t _spatialFallbacks{ 0 };
		std::atomic_uint32_t _transientFailures{ 0 };
		std::atomic_uint32_t _missedResolveFrames{ 0 };
		std::atomic_bool _renderUiFullEffectsPath{ false };
		std::atomic_bool _spatialFallbackThisFrame{ false };
		std::atomic_bool _srPublishedToFramebuffer{ false };
		bool _superResolutionSubmissionUnsafe = false;
		bool _providerPublicationOutputReady = false;
		std::uint64_t _pendingOutputFence = 0;
		bool _resolutionScalePublished = false;
		bool _upscaledThisFrame = false;
		std::optional<std::uint32_t> _lastDispatchedFrame;
		bool _imagespaceScope = false;
		bool _renderUiResolveRequired = false;
		temporal::PreUiHandoffPlan _preUiHandoff;
		bool _sceneResolved = false;
		cs::engine::ImageSpaceTriangleSwap _chainTriangle;
		cs::engine::RenderTargetSwap _vatsMaskSwap;
		bool _vatsMaskUpscaled = false;
		bool _hudlessCapturePending = false;
		// Fixed at capture so a live toggle cannot split one frame's inputs.
		bool _hudlessColorRequired = true;
		winrt::com_ptr<ID3D11ComputeShader> _copyDepthForFrameGenerationCS;
		cs::buffer::ConstantBuffer* _frameGenerationCopyCB = nullptr;

		enum class FirstPersonAlphaStage
		{
			kNone,
			kPrepared,
			kConditioned
		};

		struct FirstPersonAlphaStamp
		{
			FirstPersonAlphaStage stage = FirstPersonAlphaStage::kNone;
			std::uint64_t engineFrame = 0;
			ID3D11Texture2D* preAlphaColor = nullptr;
			ID3D11Texture2D* postAlphaColor = nullptr;
			ID3D11Texture2D* nativeMotion = nullptr;
			ID3D11Texture2D* nativeDepth = nullptr;
			ID3D11Texture2D* sharedMotion = nullptr;
			ID3D11Texture2D* sharedDepth = nullptr;
		};

		void PrepareFirstPersonAlphaInputs();
		void FinishFirstPersonAlphaInputs();
		void BeginFrameGenerationCaptureState() noexcept;
		void InvalidateFirstPersonAlphaState() noexcept;
		[[nodiscard]] bool ConsumeFirstPersonAlphaInputs(
			std::uint64_t a_engineFrame,
			ID3D11Texture2D* a_nativeMotion,
			ID3D11Texture2D* a_nativeDepth,
			ID3D11Texture2D* a_sharedMotion,
			ID3D11Texture2D* a_sharedDepth) noexcept;

		FirstPersonAlphaStamp _firstPersonAlphaStamp;

		struct FrameGenerationCopyCB
		{
			std::uint32_t renderWidth;
			std::uint32_t renderHeight;
			std::uint32_t outputWidth;
			std::uint32_t outputHeight;
			std::uint32_t useAlphaConditioning;
			std::uint32_t pad0;
			std::uint32_t pad1;
			std::uint32_t pad2;
		};

		void RejectInitialization(std::string);
		Settings settings;
		bool _superResolutionEligible = false;
	};
}
