#include "Render/FrameState.h"
#include "Render/TemporalRendererInternals.h"

namespace cs::render
{
	using namespace renderer_detail;

	TemporalRenderer::TemporalRenderer() = default;

	TemporalRenderer* TemporalRenderer::GetSingleton()
	{
		return &TemporalPipeline::Get().Renderer();
	}

	temporal::SuperResolutionMethod TemporalRenderer::GetUpscaleMethod() const
	{
		const auto effective =
			render::TemporalPipeline::Get().GetEffectiveConfiguration();
		return effective.superResolutionEnabled ? effective.superResolution : temporal::SuperResolutionMethod::kNone;
	}

	bool TemporalRenderer::IsUpscalingActive() const
	{
		auto method = GetUpscaleMethod();

		if (!IsExternalUpscaler(method)) {
			return false;
		}

		const auto extent = _renderSize.Committed();
		const auto* state = cs::engine::GetGraphicsState();
		return state &&
		       (extent.width < state->screenWidth ||
				   extent.height < state->screenHeight);
	}

	TemporalRenderer::FrameGenerationFrame& TemporalRenderer::CurrentFrameGenerationFrame() noexcept
	{
		const auto frame = GetFrameState();
		if (_frameGeneration.worldFrame != frame.worldFrame) {
			_frameGeneration = {
				.worldFrame = frame.worldFrame,
				.generate = render::TemporalPipeline::Get().CanGenerateFrame(frame)
			};
		}
		return _frameGeneration;
	}

	bool TemporalRenderer::GeneratesThisFrame() noexcept
	{
		std::scoped_lock lock(_frameGenerationMutex);
		return CurrentFrameGenerationFrame().generate;
	}

	bool TemporalRenderer::TakeFrameGenerationFrame() noexcept
	{
		bool generate = false;
		bool starved = false;
		{
			std::scoped_lock lock(_frameGenerationMutex);
			auto& record = CurrentFrameGenerationFrame();
			generate = record.generate && record.inputsReady;
			starved = record.generate && record.inputsCaptured && !record.inputsReady;
			record.generate = false;
			record.inputsReady = false;
		}
		if (starved) {
			render::TemporalPipeline::Get().FailFrameGenerationFrame(
				"captured frame-generation inputs were incomplete at Present");
		}
		return generate;
	}

	void TemporalRenderer::SetFrameGenerationInputsReady(bool a_ready) noexcept
	{
		{
			std::scoped_lock lock(_frameGenerationMutex);
			CurrentFrameGenerationFrame().inputsReady = a_ready;
		}
		if (!a_ready) {
			render::TemporalPipeline::Get().AbandonFrameGenerationFrames();
		}
	}

	std::pair<std::uint32_t, std::uint32_t> TemporalRenderer::GetRenderSize() const noexcept
	{
		const auto method = GetUpscaleMethod();
		if (!IsExternalUpscaler(method)) {
			const auto extent = render::GetRenderResolution().render;
			return { extent.width, extent.height };
		}
		const auto extent = _renderSize.Requested();
		return { extent.width, extent.height };
	}

	float TemporalRenderer::GetMipBias() const
	{
		return _mipBias.load(std::memory_order_relaxed);
	}

	void TemporalRenderer::ConfigureTAA()
	{
		auto upscaleMethod = GetUpscaleMethod();

		SetTemporalEnabled(upscaleMethod != temporal::SuperResolutionMethod::kNone);
	}

	temporal::ProviderResult TemporalRenderer::PrepareRenderSize(
		RE::BSGraphics::State* a_state,
		temporal::SuperResolutionMethod a_method)
	{
		if (!a_state || !a_state->screenWidth || !a_state->screenHeight) {
			_renderSize.SetNative(0, 0);
			return {
				.code = temporal::ProviderResultCode::kFailure,
				.message =
					"Super-resolution sizing requires a valid output extent."
			};
		}

		_renderSize.SetNative(a_state->screenWidth, a_state->screenHeight);
		if (!IsExternalUpscaler(a_method)) {
			return { .code = temporal::ProviderResultCode::kSuccess };
		}

		const temporal::SuperResolutionSizeRequest request{
			.outputWidth = a_state->screenWidth,
			.outputHeight = a_state->screenHeight,
			.qualityMode = settings.qualityMode
		};
		const auto result =
			render::TemporalPipeline::Get().QuerySuperResolutionRenderSize(
				a_method, request);
		if (!_renderSize.SetRequested(request, result)) {
			if (!result.result.Succeeded()) {
				return result.result;
			}
			return {
				.code = temporal::ProviderResultCode::kFailure,
				.sdkResult = result.result.sdkResult,
				.message =
					"The super-resolution provider returned an invalid render extent."
			};
		}
		return result.result;
	}

	void TemporalRenderer::AdoptEngineJitter(const RE::BSGraphics::State& a_state)
	{
		jitter.x = -a_state.offsetX * static_cast<float>(a_state.screenWidth) / 2.0f;
		jitter.y = a_state.offsetY * static_cast<float>(a_state.screenHeight) / 2.0f;
	}

	void TemporalRenderer::ConfigureUpscaling()
	{
		auto* state = cs::engine::GetGraphicsState();
		if (!state) {
			return;
		}

		// Fail closed before publishing any jitter, ratios, or mip bias.
		if (!RebuildSuperResolution(RebuildReason::kFrame)) {
			return;
		}
		const auto upscaleMethod = GetUpscaleMethod();
		const auto [renderWidth, renderHeight] = GetRenderSize();

		float2 screenSize{ (float)state->screenWidth, (float)state->screenHeight };
		const bool upscalerActive = IsExternalUpscaler(upscaleMethod);

		if (upscalerActive) {
			auto phaseCount = GetJitterPhaseCount(
				static_cast<std::int32_t>(renderWidth),
				static_cast<std::int32_t>(state->screenWidth));

			GetJitterOffset(
				jitter.x,
				jitter.y,
				static_cast<std::int32_t>(state->frameCount),
				phaseCount);
		} else {
			AdoptEngineJitter(*state);
		}

		// Ratios, jitter, and proxies are published after the native dynamic-resolution update.
		const float mipBias = upscalerActive ? CalculateMipBias(
												   static_cast<float>(renderWidth),
												   screenSize.x,
												   upscaleMethod == temporal::SuperResolutionMethod::kDLSS) :
		                                       0.0f;
		_mipBias.store(mipBias, std::memory_order_relaxed);
	}

	// The engine bakes the ratio into its dynamic triangle UVs until Render_PreUI.
	void TemporalRenderer::ReleaseRenderScale()
	{
		cs::engine::DropRenderScale();
		_chainTriangle.Apply();
	}

	void TemporalRenderer::PublishDynamicResolution()
	{
		auto* state = cs::engine::GetGraphicsState();
		if (!state) {
			return;
		}

		const auto method = GetUpscaleMethod();
		// Jitter is computed for any vendor method (including Native AA at scale 1.0); proxies only below native.
		const bool vendorMethod = IsExternalUpscaler(method);
		const bool scaleActive = vendorMethod &&
		                         _renderSize.Committed() != render::Extent{ state->screenWidth, state->screenHeight };
		const float widthRatio =
			scaleActive ? _renderSize.WidthRatio() : 1.0f;
		const float heightRatio =
			scaleActive ? _renderSize.HeightRatio() : 1.0f;

		if (vendorMethod) {
			const auto [renderWidth, renderHeight] = GetRenderSize();
			if (renderWidth > 0 && renderHeight > 0) {
				// FO4: the camera builder divides these offsets by the dynamic ratio.
				cs::engine::SetJitter({ -2.0f * jitter.x * widthRatio / static_cast<float>(renderWidth),
					2.0f * jitter.y * heightRatio / static_cast<float>(renderHeight) });
			}
		}

		// Build render-resolution proxies before the world composite passes use them.
		dynamicResolution.UpdateRenderTargets(widthRatio, heightRatio);

		cs::engine::SetDynamicResolution(
			widthRatio,
			heightRatio,
			widthRatio != 1.0f || heightRatio != 1.0f);
		_resolutionScalePublished = true;
	}

	void TemporalRenderer::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device) {
			RejectInitialization("Upscaling requires a D3D11 device");
			return;
		}
	}

	bool TemporalRenderer::IsDrivingFrameState() const noexcept
	{
		return _hooksInstalled.load(std::memory_order_acquire) && _resourcesReady.load(std::memory_order_acquire) && !_quarantined.load(std::memory_order_acquire) && _superResolutionEligible;
	}

	bool TemporalRenderer::IsDrivingVendorUpscaler() const
	{
		return IsDrivingFrameState() && IsExternalUpscaler(GetUpscaleMethod());
	}

	void TemporalRenderer::RestoreNativeFrameState()
	{
		_upscaledThisFrame = false;
		_srPublishedToFramebuffer.store(false, std::memory_order_release);
		cs::engine::SetJitter({});
		cs::engine::SetDynamicResolutionRatios(1.0f, 1.0f);
		if (const auto* state = cs::engine::GetGraphicsState()) {
			_renderSize.SetNative(state->screenWidth, state->screenHeight);
		} else {
			_renderSize.SetNative(0, 0);
		}
		_resolutionScalePublished = false;
		_mipBias.store(0.0f, std::memory_order_relaxed);
		ForceViewportToRenderTargetDimensions();
	}

	void TemporalRenderer::RestoreNativeFrameStateOnce()
	{
		// Restore only once before returning ratio ownership to the engine.
		if (!_resolutionScalePublished) {
			return;
		}
		RestoreNativeFrameState();
		L->warn("Upscaling stopped driving frame state; native resolution and viewport restored");
	}

	void TemporalRenderer::ScheduleNativeSuperResolutionFallback() noexcept
	{
		ClearFrameGenerationCaptureState();
		render::TemporalPipeline::Get().RequestFrameGenerationReset();
		_nativeSuperResolutionFallbackPending.store(
			true, std::memory_order_release);
	}

	void TemporalRenderer::QuarantineAfterException(const char* a_where) noexcept
	{
		const bool alreadyQuarantined =
			_quarantined.exchange(true, std::memory_order_acq_rel);
		_resourcesReady.store(false, std::memory_order_release);
		_upscaledThisFrame = false;
		ClearFrameGenerationCaptureState();
		// An entered imagespace or material scope must finish its own restoration first.
		_quarantineCleanupPending.store(true, std::memory_order_release);
		render::TemporalPipeline::Get().Quarantine(
			render::temporal::FailureDomain::kEngine,
			a_where ? a_where : "Temporal engine integration failed.");
		if (!alreadyQuarantined) {
			try {
				L->critical(
					"Upscaling quarantined after an exception in {}; cleanup is deferred to the "
					"next frame boundary",
					a_where);
			} catch (...) {
			}
		}
	}

	void TemporalRenderer::FinalizeQuarantineAtFrameBoundary() noexcept
	{
		if (!_quarantineCleanupPending.exchange(false, std::memory_order_acq_rel)) {
			return;
		}
		// Release first: its abort may apply a scaled capture.
		try {
			dynamicResolution.Release();
		} catch (...) {
		}
		try {
			RestoreNativeFrameState();
		} catch (...) {
		}
	}

	void TemporalRenderer::ApplyConfiguration(const Settings& a_settings, bool a_eligible) noexcept
	{
		settings = a_settings;
		_superResolutionEligible = a_eligible;
	}

	void TemporalRenderer::RejectInitialization(std::string a_reason)
	{
		_hooksInstalled.store(false, std::memory_order_release);
		_resourcesReady.store(false, std::memory_order_release);
		TemporalPipeline::Get().Quarantine(temporal::FailureDomain::kEngine, std::move(a_reason));
	}
}
