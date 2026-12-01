#include "Render/TemporalRendererInternals.h"

namespace cs::render
{
	using namespace renderer_detail;

	TemporalRenderer::ResourceConfiguration TemporalRenderer::GetResourceConfiguration(temporal::UpscaleMethod a_method) const noexcept
	{
		const auto* state = cs::engine::GetGraphicsState();
		const auto [width, height] = GetRenderSize();
		return {
			.method = a_method,
			.size = {
				.outputWidth = state ? state->screenWidth : 0,
				.outputHeight = state ? state->screenHeight : 0,
				.qualityMode = settings.qualityMode },
			.render = { width, height }
		};
	}

	bool TemporalRenderer::CreateUpscalingTextureResources(temporal::UpscaleMethod a_upscalemethod)
	{
		L->debug("Creating texture resources for method {} ({})",
			static_cast<int>(a_upscalemethod), magic_enum::enum_name(a_upscalemethod));

		if (!IsExternalUpscaler(a_upscalemethod)) {
			_resourceConfiguration = GetResourceConfiguration(a_upscalemethod);
			return true;
		}

		winrt::com_ptr<ID3D11Texture2D> sceneColor;
		D3D11_TEXTURE2D_DESC sceneColorDesc{};
		if (!TryGetSceneColorTexture(sceneColor, sceneColorDesc) ||
			!HasSceneColorContract(sceneColorDesc)) {
			L->error("kMain is unavailable or incompatible with the pre-tonemap scene color contract");
			return false;
		}

		D3D11_TEXTURE2D_DESC colorDesc = sceneColorDesc;
		colorDesc.Usage = D3D11_USAGE_DEFAULT;
		colorDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		colorDesc.CPUAccessFlags = 0;
		colorDesc.MiscFlags = 0;
		auto* device = cs::engine::GetDevice();
		if (!device) {
			return false;
		}

		const auto createTexture = [device](
									   const D3D11_TEXTURE2D_DESC& a_desc,
									   std::string_view a_name) {
			auto texture =
				render::TemporalPipeline::Get().CreateSuperResolutionTexture(
					a_desc, a_name);
			if (!texture) {
				return static_cast<cs::buffer::Texture2D*>(nullptr);
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.Format = a_desc.Format;
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			srvDesc.Texture2D.MostDetailedMip = 0;
			srvDesc.Texture2D.MipLevels = 1;
			texture->CreateSRV(srvDesc);

			D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
			uavDesc.Format = a_desc.Format;
			uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
			uavDesc.Texture2D.MipSlice = 0;
			texture->CreateUAV(uavDesc);
			if ((a_desc.BindFlags & D3D11_BIND_RENDER_TARGET) != 0) {
				DX::ThrowIfFailed(device->CreateRenderTargetView(
					texture->resource.get(), nullptr, texture->rtv.put()));
				cs::render::annotation::SetName(
					texture->rtv.get(), std::string(a_name) + ".RTV");
			}
			texture->SetName(
				std::string(a_name) + ".Texture",
				std::string(a_name) + ".SRV",
				std::string(a_name) + ".UAV",
				std::string(a_name) + ".RTV");
			return texture.release();
		};

		if (!upscalingTexture) {
			upscalingTexture = createTexture(
				colorDesc, "Upscaling/InputColor");
		}
		if (!superResolutionDepthTexture) {
			auto depthDesc = colorDesc;
			depthDesc.Format = DXGI_FORMAT_R32_FLOAT;
			superResolutionDepthTexture = createTexture(depthDesc, "Upscaling/SuperResolutionDepth");
		}

		auto maskDesc = colorDesc;
		maskDesc.Format = DXGI_FORMAT_R8_UNORM;
		if (!reactiveMaskTexture) {
			reactiveMaskTexture = createTexture(
				maskDesc, "Upscaling/ReactiveMask");
			// Only FSR 3 writes it; DLSS and FSR 4 read zero.
			auto* context = cs::engine::GetImmediateContext();
			if (reactiveMaskTexture && reactiveMaskTexture->uav && context) {
				const float zero[4]{};
				context->ClearUnorderedAccessViewFloat(reactiveMaskTexture->uav.get(), zero);
			}
		}
		if (!transparencyCompositionMaskTexture) {
			transparencyCompositionMaskTexture = createTexture(
				maskDesc, "Upscaling/TransparencyCompositionMask");
		}

		if (!motionVectorCopyTexture) {
			auto* motionVector = cs::engine::GetRenderTargetTexture(kMotionVectorTarget);
			if (motionVector) {
				D3D11_TEXTURE2D_DESC motionTexDesc{};
				motionVector->GetDesc(&motionTexDesc);
				motionTexDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
				motionTexDesc.CPUAccessFlags = 0;
				motionTexDesc.MiscFlags = 0;
				motionVectorCopyTexture = createTexture(
					motionTexDesc, "Upscaling/MotionVectorCopy");
			}
		}

		if (!sharpenerTexture) {
			sharpenerTexture = createTexture(
				colorDesc, "Upscaling/ProviderOutput");
		}
		if (!publicationTexture) {
			auto publicationDesc = colorDesc;
			publicationDesc.BindFlags |= D3D11_BIND_RENDER_TARGET;
			publicationTexture = createTexture(
				publicationDesc, "Upscaling/PublicationScratch");
		}

		const bool ready = HasRequiredResources(a_upscalemethod);
		if (ready)
			_resourceConfiguration = GetResourceConfiguration(a_upscalemethod);
		return ready;
	}

	bool TemporalRenderer::HasRequiredResources(temporal::UpscaleMethod a_upscalemethod) const noexcept
	{
		if (!IsExternalUpscaler(a_upscalemethod)) {
			return true;
		}

		winrt::com_ptr<ID3D11Texture2D> sceneColor;
		D3D11_TEXTURE2D_DESC sceneColorDesc{};
		if (!TryGetSceneColorTexture(sceneColor, sceneColorDesc) ||
			!HasSceneColorContract(sceneColorDesc) ||
			!MatchesTextureContract(
				upscalingTexture,
				sceneColorDesc,
				sceneColorDesc.Format) ||
			!MatchesTextureContract(
				superResolutionDepthTexture,
				sceneColorDesc,
				DXGI_FORMAT_R32_FLOAT) ||
			!MatchesTextureContract(
				motionVectorCopyTexture,
				sceneColorDesc,
				DXGI_FORMAT_R16G16_FLOAT) ||
			!MatchesTextureContract(
				reactiveMaskTexture,
				sceneColorDesc,
				DXGI_FORMAT_R8_UNORM) ||
			!MatchesTextureContract(
				transparencyCompositionMaskTexture,
				sceneColorDesc,
				DXGI_FORMAT_R8_UNORM)) {
			return false;
		}

		if (a_upscalemethod == temporal::UpscaleMethod::kFSR3 ||
			a_upscalemethod == temporal::UpscaleMethod::kFSR4) {
			return render::TemporalPipeline::Get()
			           .IsSuperResolutionRuntimeReady(a_upscalemethod) &&
			       sharpenerTexture &&
			       publicationTexture &&
			       sharpenerTexture->resource.get() != upscalingTexture->resource.get() &&
			       publicationTexture->resource.get() != upscalingTexture->resource.get() &&
			       MatchesTextureContract(
					   sharpenerTexture,
					   sceneColorDesc,
					   sceneColorDesc.Format) &&
			       MatchesTextureContract(
					   publicationTexture,
					   sceneColorDesc,
					   sceneColorDesc.Format);
		}
		return sharpenerTexture &&
		       publicationTexture &&
		       sharpenerTexture->resource.get() != upscalingTexture->resource.get() &&
		       publicationTexture->resource.get() != upscalingTexture->resource.get() &&
		       MatchesTextureContract(
				   sharpenerTexture,
				   sceneColorDesc,
				   sceneColorDesc.Format) &&
		       MatchesTextureContract(
				   publicationTexture,
				   sceneColorDesc,
				   sceneColorDesc.Format);
	}

	void TemporalRenderer::DestroyUpscalingTextureResources(temporal::UpscaleMethod a_upscalemethod)
	{
		_resourceConfiguration.reset();
		L->debug("Destroying texture resources for method {} ({})",
			static_cast<int>(a_upscalemethod), magic_enum::enum_name(a_upscalemethod));

		const auto destroy = [](cs::buffer::Texture2D*& a_texture) {
			if (!a_texture) {
				return;
			}
			a_texture->Reset();
			delete a_texture;
			a_texture = nullptr;
		};

		destroy(reactiveMaskTexture);
		destroy(transparencyCompositionMaskTexture);
		destroy(motionVectorCopyTexture);
		destroy(superResolutionDepthTexture);
		destroy(upscalingTexture);
		destroy(sharpenerTexture);
		destroy(publicationTexture);
		refractionNormalsCopy.reset();
		sceneDepthCopy.reset();
		pipboyMaskCopy.reset();
		vatsMaskFull.reset();
		motionVectorSourceCopy.reset();
		preAlphaSceneCopy.reset();
		_preAlphaSceneFrame.reset();
	}

	bool TemporalRenderer::EnsureShaderReadableCopy(
		std::unique_ptr<cs::buffer::Texture2D>& a_copy,
		ID3D11Texture2D* a_source,
		DXGI_FORMAT a_viewFormat,
		std::string_view a_name,
		bool a_renderTarget)
	{
		D3D11_TEXTURE2D_DESC desc{};
		a_source->GetDesc(&desc);
		if (a_copy) {
			D3D11_TEXTURE2D_DESC current{};
			a_copy->resource->GetDesc(&current);
			if (current.Width == desc.Width && current.Height == desc.Height && current.Format == desc.Format) {
				return true;
			}
			a_copy.reset();
		}

		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (a_renderTarget ? D3D11_BIND_RENDER_TARGET : 0u);
		desc.CPUAccessFlags = 0;
		desc.MiscFlags = 0;
		auto copy = std::make_unique<cs::buffer::Texture2D>(desc);
		if (a_renderTarget) {
			copy->CreateRTV();
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
		srvDesc.Format = a_viewFormat;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
		copy->CreateSRV(srvDesc);
		copy->SetName(
			std::string(a_name) + ".Texture",
			std::string(a_name) + ".SRV",
			std::string(a_name) + ".UAV",
			std::string(a_name) + ".RTV");
		a_copy = std::move(copy);
		return a_copy->srv != nullptr;
	}

	bool TemporalRenderer::CheckResources(temporal::UpscaleMethod a_upscalemethod)
	{
		const auto configuration = GetResourceConfiguration(a_upscalemethod);
		const auto previousUpscaleMode = _resourceConfiguration ?
		                                     _resourceConfiguration->method :
		                                     temporal::UpscaleMethod::kTAA;
		const auto previousQualityMode = _resourceConfiguration ?
		                                     _resourceConfiguration->size.qualityMode :
		                                     std::numeric_limits<std::uint32_t>::max();

		// Provider contexts are quality-sized.
		if (_resourceConfiguration == configuration &&
			HasRequiredResources(a_upscalemethod)) {
			return true;
		}

		L->debug("Resource change detected - Upscale: {} ({}) -> {} ({}), quality: {} -> {}",
			static_cast<int>(previousUpscaleMode), magic_enum::enum_name(previousUpscaleMode),
			static_cast<int>(a_upscalemethod), magic_enum::enum_name(a_upscalemethod),
			previousQualityMode, settings.qualityMode);

		const auto release =
			render::TemporalPipeline::Get().DestroySuperResolutionResources(previousUpscaleMode);
		if (!release.Succeeded()) {
			render::TemporalPipeline::Get().PostFailure(
				release.failureDomain ==
						render::temporal::FailureDomain::kNone ?
					render::temporal::FailureDomain::kSuperResolution :
					release.failureDomain,
				release.message.empty() ? "Super-resolution resources could not be retired." : release.message);
			return false;
		}

		DestroyUpscalingTextureResources(a_upscalemethod);

		const bool ok = CreateUpscalingTextureResources(a_upscalemethod);

		render::TemporalPipeline::Get().RequestSuperResolutionReset();
		render::TemporalPipeline::Get().RequestFrameGenerationReset();
		return ok;
	}

	ID3D11ComputeShader* TemporalRenderer::GetEncodeTexturesCS()
	{
		auto upscaleMethod = GetUpscaleMethod();
		uint methodIndex = (uint)upscaleMethod;

		if (!encodeTexturesCS[methodIndex]) {
			L->debug("Compiling EncodeTexturesCS.hlsl for upscale method {}", methodIndex);

			cs::util::ShaderDefines defines = { { "DEPTH_OUTPUT", "1" } };

			switch (upscaleMethod) {
			case temporal::UpscaleMethod::kDLSS:
				defines.push_back({ "DLSS", "" });
				break;
			case temporal::UpscaleMethod::kFSR3:
			case temporal::UpscaleMethod::kFSR4:
				defines.push_back({ "FSR", "" });
				break;
			default:
				break;
			}

			encodeTexturesCS[methodIndex] = cs::util::CompileComputeShader(std::format("Upscaling/EncodeTextures[{}].CS", methodIndex), kEncodeTexturesPath, defines);
		}
		return encodeTexturesCS[methodIndex].get();
	}

	ID3D11ComputeShader* TemporalRenderer::GetReactiveMaskCS()
	{
		if (!reactiveMaskCS) {
			L->debug("Compiling ReactiveMaskCS.hlsl");
			reactiveMaskCS = cs::util::CompileComputeShader("Upscaling/ReactiveMask.CS", kReactiveMaskPath);
		}
		return reactiveMaskCS.get();
	}

	ID3D11ComputeShader* TemporalRenderer::GetSanitizeColorCS()
	{
		if (!sanitizeColorCS) {
			L->debug("Compiling SanitizeColorCS.hlsl");
			sanitizeColorCS = cs::util::CompileComputeShader("Upscaling/SanitizeColor.CS", kSanitizeColorPath);
		}
		return sanitizeColorCS.get();
	}

	ID3D11PixelShader* TemporalRenderer::GetDepthRefractionUpscalePS()
	{
		if (!depthRefractionUpscalePS) {
			L->debug("Compiling DepthRefractionUpscalePS.hlsl");
			depthRefractionUpscalePS = cs::util::CompilePixelShader("Upscaling/DepthRefractionUpscale.PS", kDepthRefractionUpscalePath);
		}

		return depthRefractionUpscalePS.get();
	}

	ID3D11PixelShader* TemporalRenderer::GetChainInputsUpscalePS()
	{
		if (!chainInputsUpscalePS) {
			L->debug("Compiling ChainInputsUpscalePS.hlsl");
			chainInputsUpscalePS = cs::util::CompilePixelShader("Upscaling/ChainInputsUpscale.PS", kChainInputsUpscalePath);
		}
		return chainInputsUpscalePS.get();
	}

	ID3D11VertexShader* TemporalRenderer::GetUpscaleVS()
	{
		if (!upscaleVS) {
			L->debug("Compiling UpscaleVS.hlsl");
			upscaleVS = cs::util::CompileVertexShader("Upscaling/Fullscreen.VS", kUpscaleVSPath);
		}

		return upscaleVS.get();
	}

	ID3D11PixelShader* TemporalRenderer::GetSpatialFallbackPS()
	{
		if (!spatialFallbackPS) {
			L->debug("Compiling SpatialFallbackPS.hlsl");
			spatialFallbackPS = cs::util::CompilePixelShader("Upscaling/SpatialFallback.PS", kSpatialFallbackPath);
		}
		return spatialFallbackPS.get();
	}

	void TemporalRenderer::SetupResources()
	{
		auto* device = cs::engine::GetDevice();
		if (!device) {
			L->error("Renderer device is not ready; resources were not created");
			return;
		}

		D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
		depthStencilDesc.DepthEnable = true;
		depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		depthStencilDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;
		depthStencilDesc.StencilEnable = false;

		DX::ThrowIfFailed(device->CreateDepthStencilState(&depthStencilDesc, upscaleDepthStencilState.put()));
		cs::render::annotation::SetName(
			upscaleDepthStencilState.get(), "Upscaling/DepthUpscale.DepthStencilState");

		if (!jitterCB) {
			jitterCB = new cs::buffer::ConstantBuffer(cs::buffer::ConstantBufferDesc<JitterCB>());
			jitterCB->SetName("Upscaling/JitterConstants.Buffer");
		}

		if (!upscalingDataCB) {
			upscalingDataCB =
				new cs::buffer::ConstantBuffer(cs::buffer::ConstantBufferDesc<UpscalingDataCB>());
			upscalingDataCB->SetName("Upscaling/Constants.Buffer");
		}

		if (!_frameGenerationCopyCB) {
			_frameGenerationCopyCB =
				new cs::buffer::ConstantBuffer(cs::buffer::ConstantBufferDesc<FrameGenerationCopyCB>());
			_frameGenerationCopyCB->SetName(
				"Upscaling/FrameGenerationCopyConstants.Buffer");
		}

		D3D11_BLEND_DESC blendDesc = {};
		blendDesc.AlphaToCoverageEnable = false;
		blendDesc.IndependentBlendEnable = false;
		blendDesc.RenderTarget[0].BlendEnable = false;
		blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		DX::ThrowIfFailed(device->CreateBlendState(&blendDesc, upscaleBlendState.put()));
		cs::render::annotation::SetName(
			upscaleBlendState.get(), "Upscaling/DepthUpscale.BlendState");

		D3D11_RASTERIZER_DESC rasterizerDesc = {};
		rasterizerDesc.FillMode = D3D11_FILL_SOLID;
		rasterizerDesc.CullMode = D3D11_CULL_NONE;
		rasterizerDesc.FrontCounterClockwise = false;
		rasterizerDesc.DepthBias = 0;
		rasterizerDesc.DepthBiasClamp = 0.0f;
		rasterizerDesc.SlopeScaledDepthBias = 0.0f;
		rasterizerDesc.DepthClipEnable = false;
		rasterizerDesc.ScissorEnable = false;
		rasterizerDesc.MultisampleEnable = false;
		rasterizerDesc.AntialiasedLineEnable = false;
		DX::ThrowIfFailed(device->CreateRasterizerState(&rasterizerDesc, upscaleRasterizerState.put()));
		cs::render::annotation::SetName(
			upscaleRasterizerState.get(), "Upscaling/DepthUpscale.RasterizerState");

		const auto method = GetUpscaleMethod();
		const auto sizeResult =
			PrepareRenderSize(cs::engine::GetGraphicsState(), method);
		const bool resourcesReady =
			sizeResult.Succeeded() && CheckResources(method);
		const bool ok =
			resourcesReady && PreflightExternalResolve(method);
		_spatialFallbackPreflightReady.store(ok, std::memory_order_release);

		if (render::TemporalPipeline::Get().IsFrameGenerationPresenterActive() && !_copyDepthForFrameGenerationCS) {
			_copyDepthForFrameGenerationCS = cs::util::CompileComputeShader("Upscaling/CopyDepthForFrameGeneration.CS", kCopyDepthForFrameGenerationPath);
			if (!_copyDepthForFrameGenerationCS) {
				render::TemporalPipeline::Get().FailFrameGenerationFrame(
					"depth capture shader compilation failed");
			}
		}

		// Failed setup prevents the plugin from committing reduced-resolution rendering.
		_resourcesReady.store(ok, std::memory_order_release);
		if (ok) {
			_renderSize.CommitRequested();
			L->info("Created upscaling resources after render-target creation");
		} else if (IsExternalUpscaler(method)) {
			if (!sizeResult.Succeeded()) {
				render::TemporalPipeline::Get().PostFailure(
					render::temporal::FailureDomain::kSuperResolution,
					std::format(
						"Super-resolution render-size query failed: {} (SDK {})",
						sizeResult.message,
						sizeResult.sdkResult));
			} else {
				render::TemporalPipeline::Get().PostFailure(
					render::temporal::FailureDomain::kEngine,
					"External super resolution resources failed preflight before reduced-resolution commitment.");
			}
			RestoreNativeFrameState();
			L->error(
				"Upscaling resources were not created after render-target creation; "
				"the game renders natively");
		}
	}

	void TemporalRenderer::InvalidateEngineDerivedResources()
	{
		InvalidateFirstPersonAlphaState();
		dynamicResolution.Release();
		_superResolutionDebugSnapshot.request.Invalidate();
		ResetDebugSnapshotResources();
		_frameGenerationDebugSnapshot.request.Invalidate();
		ResetFrameGenerationDebugSnapshotResources();
		// Restore native ratios/offsets and clear the latch so a later non-driving frame can't strand a sub-rect.
		RestoreNativeFrameState();
		_resourcesReady.store(false, std::memory_order_release);
		_spatialFallbackPreflightReady.store(false, std::memory_order_release);

		const auto method = GetUpscaleMethod();
		const auto release =
			render::TemporalPipeline::Get().DestroySuperResolutionResources(method);
		if (!release.Succeeded()) {
			render::TemporalPipeline::Get().PostFailure(
				release.failureDomain ==
						render::temporal::FailureDomain::kNone ?
					render::temporal::FailureDomain::kSuperResolution :
					release.failureDomain,
				release.message.empty() ? "Super-resolution resources could not be retired." : release.message);
			return;
		}

		DestroyUpscalingTextureResources(method);
		_upscaledThisFrame = false;
		_spatialFallbackThisFrame.store(false, std::memory_order_release);
		_srPublishedToFramebuffer.store(false, std::memory_order_release);

		auto* state = cs::engine::GetGraphicsState();
		const auto sizeResult = PrepareRenderSize(state, method);
		bool recreated = sizeResult.Succeeded();
		recreated = recreated &&
		            CreateUpscalingTextureResources(method);
		recreated = recreated && PreflightExternalResolve(method);
		if (recreated) {
			_renderSize.CommitRequested();
		} else {
			if (IsExternalUpscaler(method)) {
				if (!sizeResult.Succeeded()) {
					render::TemporalPipeline::Get().PostFailure(
						render::temporal::FailureDomain::kSuperResolution,
						std::format(
							"Super-resolution render-size query failed: {} (SDK {})",
							sizeResult.message,
							sizeResult.sdkResult));
				} else {
					render::TemporalPipeline::Get().PostFailure(
						render::temporal::FailureDomain::kEngine,
						"External super resolution resources failed resize preflight before reduced-resolution commitment.");
				}
			}
			RestoreNativeFrameState();
		}
		_resourcesReady.store(recreated, std::memory_order_release);
		render::TemporalPipeline::Get().RequestSuperResolutionReset();
		render::TemporalPipeline::Get().RequestFrameGenerationReset();
	}
}
