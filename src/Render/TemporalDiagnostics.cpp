#include "Render/TemporalRendererInternals.h"

namespace cs::render
{
	using namespace renderer_detail;

	namespace
	{
		struct SnapshotFailureText
		{
			std::string_view name;
			std::string_view providerOutput;
		};

		// Indexed by DebugSnapshotChannel::Failure.
		constexpr std::array<SnapshotFailureText, 7> kSnapshotFailures{ {
			{ "none", "Frozen RT0 provider-output snapshot is pending." },
			{ "no_device", "RT0 provider output preview is unavailable: no D3D11 device." },
			{ "no_context", "RT0 provider output preview is unavailable: no D3D11 context." },
			{ "no_texture", "RT0 provider output preview is unavailable: the scene color target (kMain) has no texture." },
			{ "unsupported_format", "RT0 provider output preview is unavailable: the scene color target (kMain) has no safe SRV format." },
			{ "texture_creation_failed", "RT0 provider output preview is unavailable: preview texture creation failed." },
			{ "view_creation_failed", "RT0 provider output preview is unavailable: preview SRV creation failed." },
		} };

		const SnapshotFailureText& FailureText(DebugSnapshotChannel::Failure a_failure) noexcept
		{
			return kSnapshotFailures[static_cast<std::size_t>(a_failure)];
		}
	}

	std::span<const FeatureDebugView> TemporalRenderer::GetDebugViews() const noexcept
	{
		static constexpr std::array views{
			FeatureDebugView{
				.id = "render_subrect",
				.label = "Active render sub-rect (scene color)",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider = [](const Feature&) {
					return TemporalRenderer::GetSingleton()->GetSuperResolutionDebugTexture(DebugView::kRenderSubrect, "Frozen scene-color snapshot is pending.");
				} },
			FeatureDebugView{ .id = "render_proxy", .label = "Render-resolution proxy (scene color)", .kind = FeatureDebugViewKind::kTexturePreview, .textureProvider = [](const Feature&) {
								 return TemporalRenderer::GetSingleton()->GetSuperResolutionDebugTexture(DebugView::kProxy, "Frozen scene-color proxy snapshot is pending.");
							 } },
			FeatureDebugView{ .id = "motion_vectors", .label = "Provider motion-vector input", .kind = FeatureDebugViewKind::kTexturePreview, .textureProvider = [](const Feature&) {
								 return TemporalRenderer::GetSingleton()->GetSuperResolutionDebugTexture(DebugView::kMotionVectors, "Frozen motion-vector snapshot is pending.");
							 } },
			FeatureDebugView{ .id = "provider_output", .label = "Provider output (RT0)", .kind = FeatureDebugViewKind::kTexturePreview, .textureProvider = [](const Feature&) {
								 const auto* renderer = TemporalRenderer::GetSingleton();
								 return renderer->GetSuperResolutionDebugTexture(DebugView::kProviderOutput, FailureText(renderer->_superResolutionSnapshot.GetFailure()).providerOutput);
							 } }
		};
		return views;
	}

	DebugSnapshotChannel::DebugSnapshotChannel(const char* a_textureName, const char* a_viewName, std::string_view a_logName) noexcept :
		_textureName(a_textureName), _viewName(a_viewName), _logName(a_logName)
	{}

	void DebugSnapshotChannel::Select(std::uint32_t a_view) noexcept
	{
		if (_selected.exchange(a_view, std::memory_order_acq_rel) == a_view)
			return;
		_request.Reset();
		_request.Select(a_view != 0);
		ReleaseResources();
	}

	void DebugSnapshotChannel::Invalidate() noexcept
	{
		_request.Invalidate();
		ReleaseResources();
	}

	void DebugSnapshotChannel::ReleaseResources() noexcept
	{
		_texture = nullptr;
		_view = nullptr;
		_sourceDesc = {};
		_capturedView = 0;
		Fail(Failure::kNone);
		_result = S_OK;
	}

	void DebugSnapshotChannel::Refresh() noexcept
	{
		if (HasSelection())
			_request.Refresh();
	}

	bool DebugSnapshotChannel::Capture(std::uint32_t a_view, ID3D11ShaderResourceView* a_source)
	{
		if (Selected() != a_view || !a_source)
			return false;
		winrt::com_ptr<ID3D11Resource> sourceResource;
		a_source->GetResource(sourceResource.put());
		winrt::com_ptr<ID3D11Texture2D> sourceTexture;
		if (!sourceResource ||
			FAILED(sourceResource->QueryInterface(
				IID_PPV_ARGS(sourceTexture.put())))) {
			return false;
		}
		D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc{};
		a_source->GetDesc(&viewDesc);
		return Capture(a_view, sourceTexture.get(), viewDesc);
	}

	bool DebugSnapshotChannel::Capture(
		std::uint32_t a_view,
		ID3D11Texture2D* a_source,
		const D3D11_SHADER_RESOURCE_VIEW_DESC& a_viewDesc)
	{
		const auto request = _request.Pending();
		if (!request)
			return false;
		if (!a_source) {
			Fail(Failure::kNoTexture);
			return false;
		}
		auto* device = cs::engine::GetDevice();
		auto* context = cs::engine::GetImmediateContext();
		if (!device) {
			Fail(Failure::kNoDevice);
			return false;
		}
		if (!context) {
			Fail(Failure::kNoContext);
			return false;
		}

		D3D11_TEXTURE2D_DESC sourceDesc{};
		a_source->GetDesc(&sourceDesc);
		const bool needsResources = !_texture || !_view ||
		                            !HaveSameTextureDescription(sourceDesc, _sourceDesc);
		if (needsResources) {
			auto snapshotDesc = sourceDesc;
			snapshotDesc.Usage = D3D11_USAGE_DEFAULT;
			snapshotDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			snapshotDesc.CPUAccessFlags = 0;
			snapshotDesc.MiscFlags = 0;

			winrt::com_ptr<ID3D11Texture2D> snapshot;
			winrt::com_ptr<ID3D11ShaderResourceView> snapshotView;
			auto result =
				device->CreateTexture2D(&snapshotDesc, nullptr, snapshot.put());
			if (FAILED(result)) {
				Fail(Failure::kTextureCreationFailed);
			} else {
				result = device->CreateShaderResourceView(
					snapshot.get(), &a_viewDesc, snapshotView.put());
				if (FAILED(result))
					Fail(Failure::kViewCreationFailed);
			}
			if (FAILED(result)) {
				if (result != _result) {
					L->error(
						"{} allocation failed: HRESULT {:#010x}",
						_logName,
						static_cast<std::uint32_t>(result));
				}
				_result = result;
				return false;
			}
			cs::render::annotation::SetName(snapshot.get(), _textureName);
			cs::render::annotation::SetName(snapshotView.get(), _viewName);
			_texture = std::move(snapshot);
			_view = std::move(snapshotView);
			_sourceDesc = sourceDesc;
		}

		cs::render::annotation::ScopedEvent event("Temporal::CaptureDebugSnapshot");
		cs::engine::CopyResourcePreservingOM(context, _texture.get(), a_source);
		_capturedView = a_view;
		Fail(Failure::kNone);
		_result = S_OK;
		_request.Captured(request);
		return true;
	}

	FeatureDebugTexture DebugSnapshotChannel::Get(std::uint32_t a_view, std::string_view a_unavailableText) const
	{
		FeatureDebugTexture texture{ .unavailableText = a_unavailableText };
		if (!a_view || Selected() != a_view || !_request.Ready() ||
			_capturedView != a_view || !_view) {
			return texture;
		}
		texture.texture = _view.get();
		texture.width = _sourceDesc.Width;
		texture.height = _sourceDesc.Height;
		return texture;
	}

	FeatureDebugTexture TemporalRenderer::GetFrameGenerationDebugTexture(
		FrameGenerationDebugResource a_view) const
	{
		return _frameGenerationSnapshot.Get(
			static_cast<std::uint32_t>(a_view) + 1,
			"Frozen frame-generation snapshot is pending.");
	}

	void TemporalRenderer::CaptureFrameGenerationDebugSnapshot(
		std::initializer_list<FrameGenerationDebugResource> a_stage)
	{
		const auto view = _frameGenerationSnapshot.Selected();
		if (!view)
			return;
		const auto resource = static_cast<FrameGenerationDebugResource>(view - 1);
		if (std::ranges::find(a_stage, resource) == a_stage.end())
			return;
		const auto source =
			render::TemporalPipeline::Get().GetFrameGenerationDebugTexture(resource);
		_frameGenerationSnapshot.Capture(view, source.srv);
	}

	FeatureDebugTexture TemporalRenderer::GetSuperResolutionDebugTexture(
		DebugView a_view,
		std::string_view a_unavailableText) const
	{
		return _superResolutionSnapshot.Get(static_cast<std::uint32_t>(a_view), a_unavailableText);
	}

	void TemporalRenderer::CaptureSelectedDebugSnapshot()
	{
		if (!_superResolutionSnapshot.Pending())
			return;

		const auto selected = static_cast<DebugView>(_superResolutionSnapshot.Selected());
		const auto capture = [&](ID3D11ShaderResourceView* a_view) {
			D3D11_TEXTURE2D_DESC desc{};
			if (TryDescribeTextureView(a_view, desc))
				_superResolutionSnapshot.Capture(static_cast<std::uint32_t>(selected), a_view);
		};
		if (selected == DebugView::kRenderSubrect) {
			capture(cs::engine::GetRenderTargetSRV(kSceneColorTarget));
			return;
		}
		if (selected == DebugView::kProxy) {
			const auto proxy = dynamicResolution.GetProxyTexture(kSceneColorTarget);
			if (proxy.view)
				_superResolutionSnapshot.Capture(static_cast<std::uint32_t>(selected), proxy.view);
			return;
		}
		if (selected == DebugView::kMotionVectors) {
			const auto method = GetUpscaleMethod();
			ID3D11ShaderResourceView* view = nullptr;
			if (method == temporal::SuperResolutionMethod::kDLSS &&
				motionVectorCopyTexture) {
				view = motionVectorCopyTexture->srv.get();
			} else if (IsExternalUpscaler(method)) {
				view =
					cs::engine::GetRenderTargetSRV(kMotionVectorTarget);
			}
			capture(view);
			return;
		}
		if (selected != DebugView::kProviderOutput ||
			!_srPublishedToFramebuffer.load(std::memory_order_acquire)) {
			return;
		}

		using Failure = DebugSnapshotChannel::Failure;
		const auto fail = [&](Failure a_failure, DXGI_FORMAT a_source = DXGI_FORMAT_UNKNOWN, DXGI_FORMAT a_viewFormat = DXGI_FORMAT_UNKNOWN) {
			_superResolutionSnapshot.Fail(a_failure);
			CS_LOG_ONCE_BY_KEY(
				L,
				spdlog::level::warn,
				static_cast<int>(a_failure),
				"{} Source format {}, view format {}.",
				FailureText(a_failure).providerOutput,
				static_cast<std::uint32_t>(a_source),
				static_cast<std::uint32_t>(a_viewFormat));
		};
		auto* device = cs::engine::GetDevice();
		winrt::com_ptr<ID3D11Texture2D> frameBuffer;
		D3D11_TEXTURE2D_DESC frameBufferDesc{};
		if (!device) {
			fail(Failure::kNoDevice);
			return;
		}
		if (!TryGetSceneColorTexture(frameBuffer, frameBufferDesc)) {
			fail(Failure::kNoTexture);
			return;
		}

		const auto viewFormat =
			GetProviderOutputPreviewViewFormat(frameBufferDesc.Format);
		UINT formatSupport = 0;
		if (viewFormat == DXGI_FORMAT_UNKNOWN ||
			FAILED(device->CheckFormatSupport(viewFormat, &formatSupport)) ||
			(formatSupport & D3D11_FORMAT_SUPPORT_TEXTURE2D) == 0 ||
			(formatSupport & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) == 0) {
			fail(Failure::kUnsupportedFormat, frameBufferDesc.Format, viewFormat);
			return;
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc{};
		viewDesc.Format = viewFormat;
		if (frameBufferDesc.SampleDesc.Count > 1) {
			if (frameBufferDesc.ArraySize == 1) {
				viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
			} else {
				viewDesc.ViewDimension =
					D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY;
				viewDesc.Texture2DMSArray.ArraySize =
					frameBufferDesc.ArraySize;
			}
		} else if (frameBufferDesc.ArraySize == 1) {
			viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			viewDesc.Texture2D.MipLevels = frameBufferDesc.MipLevels;
		} else {
			viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
			viewDesc.Texture2DArray.MipLevels = frameBufferDesc.MipLevels;
			viewDesc.Texture2DArray.ArraySize = frameBufferDesc.ArraySize;
		}
		_superResolutionSnapshot.Capture(
			static_cast<std::uint32_t>(DebugView::kProviderOutput),
			frameBuffer.get(),
			viewDesc);
	}

	void TemporalRenderer::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		const auto topology = render::TemporalPipeline::Get().GetStatus();
		const auto method = GetUpscaleMethod();
		const auto [renderWidth, renderHeight] = GetRenderSize();
		const auto* state = cs::engine::GetGraphicsState();
		const auto* renderTargetManager = cs::engine::GetRenderTargetManager();
		const std::uint32_t fullWidth = state ? state->screenWidth : 0;
		const std::uint32_t fullHeight = state ? state->screenHeight : 0;
		const auto resolution = GetRenderResolution();
		a_sink
			.Field("enabled", settings.enabled)
			.Field(
				"requested_method",
				static_cast<std::int64_t>(
					static_cast<std::uint8_t>(topology.requested.superResolution)))
			.Field(
				"effective_method",
				static_cast<std::int64_t>(
					static_cast<std::uint8_t>(topology.effective.superResolution)))
			.Field("pending_restart", topology.pending.required)
			.Field("topology_failure", topology.failure)
			.Field(
				"reset_epoch_requested",
				static_cast<std::int64_t>(
					topology.superResolutionResetRequested))
			.Field(
				"reset_epoch_consumed",
				static_cast<std::int64_t>(
					topology.superResolutionResetConsumed))
			.Field("resources_ready", _resourcesReady.load(std::memory_order_acquire))
			.Field("hooks_installed", _hooksInstalled.load(std::memory_order_acquire))
			.Field("method", static_cast<std::int64_t>(static_cast<int>(method)))
			.Field("method_name", UpscaleMethodName(method))
			.Field("quality_mode", static_cast<std::int64_t>(settings.qualityMode))
			.Field("quality_mode_name", QualityModeName(settings.qualityMode))
			.Field(
				"dlss_available",
				render::TemporalPipeline::Get()
					.IsSuperResolutionRuntimeReady(
						render::temporal::SuperResolutionMethod::kDLSS))
			.Field(
				"fsr_available",
				render::TemporalPipeline::Get()
					.IsSuperResolutionRuntimeReady(
						render::temporal::SuperResolutionMethod::kFSR3))
			.Field(
				"fsr4_available",
				render::TemporalPipeline::Get()
					.IsSuperResolutionRuntimeReady(
						render::temporal::SuperResolutionMethod::kFSR4))
			.Field("upscaling_active", IsUpscalingActive())
			.Field("dynamic_resolution_available", renderTargetManager != nullptr)
			.Field("proxies_ready", dynamicResolution.HasProxies())
			.Field("full_width", static_cast<std::int64_t>(fullWidth))
			.Field("full_height", static_cast<std::int64_t>(fullHeight))
			.Field("render_width", static_cast<std::int64_t>(renderWidth))
			.Field("render_height", static_cast<std::int64_t>(renderHeight))
			.Field("active_width", static_cast<std::int64_t>(resolution.render.width))
			.Field("active_height", static_cast<std::int64_t>(resolution.render.height))
			.Field("dynamic_width_ratio", static_cast<double>(resolution.widthRatio))
			.Field("dynamic_height_ratio", static_cast<double>(resolution.heightRatio))
			.Field("scale_published", _resolutionScalePublished)
			.Field("provider_failures", static_cast<std::int64_t>(_providerFailures.load(std::memory_order_relaxed)))
			.Field("spatial_fallbacks", static_cast<std::int64_t>(_spatialFallbacks.load(std::memory_order_relaxed)))
			.Field("sr_transient_failures", static_cast<std::int64_t>(_transientFailures.load(std::memory_order_relaxed)))
			.Field("spatial_fallback_preflight_ready", _spatialFallbackPreflightReady.load(std::memory_order_acquire))
			.Field("spatial_fallback_this_frame", _spatialFallbackThisFrame.load(std::memory_order_acquire))
			.Field("missed_resolve_frames", static_cast<std::int64_t>(_missedResolveFrames.load(std::memory_order_relaxed)))
			.Field("render_ui_full_effects_path", _renderUiFullEffectsPath.load(std::memory_order_acquire))
			.Field("resolve_seam_seen", _resolveSeamSeen.load(std::memory_order_acquire))
			.Field("native_fallback_pending", _nativeSuperResolutionFallbackPending.load(std::memory_order_acquire))
			.Field("sr_published_to_framebuffer", _srPublishedToFramebuffer.load(std::memory_order_acquire))
			.Field("debug_snapshot_revision", _superResolutionSnapshot.Revision())
			.Field("debug_snapshot_refresh_pending", _superResolutionSnapshot.Pending())
			.Field("debug_snapshot_failure", FailureText(_superResolutionSnapshot.GetFailure()).name)
			.Field("resolution_scale_x", static_cast<double>(_renderSize.WidthRatio()))
			.Field("resolution_scale_y", static_cast<double>(_renderSize.HeightRatio()))
			.Field("mip_bias", static_cast<double>(_mipBias.load(std::memory_order_relaxed)))
			.Field("dispatches", static_cast<std::int64_t>(_upscaleDispatches.load(std::memory_order_relaxed)))
			.Field("sr_reset_submissions", static_cast<std::int64_t>(_resetSubmissions.load(std::memory_order_relaxed)));
	}
}
