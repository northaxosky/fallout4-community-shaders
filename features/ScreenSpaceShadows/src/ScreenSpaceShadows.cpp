#include "ScreenSpaceShadows.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"

#include <DirectXMath.h>
#include <d3d11.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <toml++/toml.hpp>

#include "LightLimitFix.h"
#include "Log.h"
#include "LogThrottle.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/RenderExtents.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "ScreenSpaceShadowsMath.h"
#include "Settings/FeatureConfig.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "World/Sky.h"

#pragma warning(push)
#pragma warning(disable: 4244 4838)
#include "bend_sss_cpu.h"
#pragma warning(pop)

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.screenspaceshadows");

		constexpr const wchar_t* kRaymarchPath = L"Data\\Shaders\\ScreenSpaceShadows\\RaymarchCS.hlsl";
		constexpr const wchar_t* kLocalContactPath = L"Data\\Shaders\\ScreenSpaceShadows\\LocalContactCS.hlsl";
		// View depth past which the shadows are too small to see; MAX_DISTANCE.
		constexpr float kContactMaxDistance = 1024.0f;

		constexpr std::uint8_t kWhiteR8Unorm = 0xFF;

		constexpr bool Covers(render::Extent a_available, render::Extent a_required) noexcept
		{
			return a_required.IsValid() && a_available.width >= a_required.width && a_available.height >= a_required.height;
		}

		// Engine depth uses near=0, far=1.
		constexpr float kFarDepthValue = 1.0f;
		constexpr float kNearDepthValue = 0.0f;

		std::unique_ptr<cs::buffer::Texture2D> CreateShadowTexture(
			std::uint32_t a_width, std::uint32_t a_height, DXGI_FORMAT a_format, std::string_view a_name)
		{
			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = a_width;
			desc.Height = a_height;
			desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
			desc.Format = a_format;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
			auto texture = std::make_unique<cs::buffer::Texture2D>(desc);
			D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
			srv.Format = a_format;
			srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			srv.Texture2D.MipLevels = 1;
			texture->CreateSRV(srv);
			D3D11_UNORDERED_ACCESS_VIEW_DESC uav{};
			uav.Format = a_format;
			uav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
			texture->CreateUAV(uav);
			texture->SetName(std::format("{}.Texture", a_name), std::format("{}.SRV", a_name), std::format("{}.UAV", a_name));
			return texture;
		}

	}

	ScreenSpaceShadows* ScreenSpaceShadows::GetSingleton()
	{
		static ScreenSpaceShadows instance;
		return &instance;
	}

	std::span<const FeatureDebugView>
	ScreenSpaceShadows::GetDebugViews() const noexcept
	{
		static constexpr std::array views{
			FeatureDebugView{
				.id = "shadow_mask",
				.label = "Shadow-mask preview",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider = [](const Feature& a_feature) {
					return static_cast<const ScreenSpaceShadows&>(a_feature)
			            .GetShadowMaskDebugTexture();
				} }
		};
		return views;
	}

	FeatureDebugTexture
	ScreenSpaceShadows::GetShadowMaskDebugTexture() const
	{
		FeatureDebugTexture texture{
			.unavailableText = "Mask not allocated."
		};
		if (!GetDebugView() || !_maskTexture || !_maskTexture->srv || _allocWidth == 0 || _allocHeight == 0) {
			return texture;
		}
		texture.texture = _maskTexture->srv.get();
		texture.width = _allocWidth;
		texture.height = _allocHeight;
		return texture;
	}

	void ScreenSpaceShadows::Load()
	{
		// FO4: directional consumers execute inside DeferredLightsImpl under shader ownership.
		const bool replacementRegistered =
			cs::engine::RegisterFeatureShaderBindings(*this, [](engine::ShaderReplacementRegistration& registration) {
				registration.bind = [](ID3D11DeviceContext* a_context) { GetSingleton()->BindLocalContact(a_context); };
				registration.bindWhileDisabled = true;
			});
		if (!replacementRegistered) {
			FailLoad("Failed to register the ScreenSpaceShadows light shader replacements");
			return;
		}

		if (!cs::engine::RegisterPreDeferredLightsImpl(*this, [this] {
				OnPreDeferredLights();
				DrawLocalContactShadows();
				Prepass();
			})) {
			FailLoad("Screen Space Shadows requires the deferred lights hook.");
			return;
		}
		L->info(
			"Registered deferred-lights callbacks (enabled={}).",
			IsEnabled());
	}

	void ScreenSpaceShadows::CreateShadowTextures(std::uint32_t a_width, std::uint32_t a_height)
	{
		// Half resolution, traced at a quarter; the mask comes last to mark all ready.
		const auto half = [](std::uint32_t a_size) { return (a_size + 1) / 2; };
		_localContactTraceTexture = CreateShadowTexture(half(half(a_width)), half(half(a_height)), DXGI_FORMAT_R16G16_FLOAT, "ScreenSpaceShadows/LocalContactTrace");
		_localContactTexture = CreateShadowTexture(half(a_width), half(a_height), DXGI_FORMAT_R16G16_FLOAT, "ScreenSpaceShadows/LocalContact");
		_maskTexture = CreateShadowTexture(a_width, a_height, DXGI_FORMAT_R8G8_UNORM, "ScreenSpaceShadows/Mask");
		_allocWidth = a_width;
		_allocHeight = a_height;
	}

	void ScreenSpaceShadows::PublishRequiredMaskExtent(render::Extent a_required)
	{
		_requiredMaskExtent = a_required;
		_requiredMaskWidthTelemetry.store(a_required.width, std::memory_order_relaxed);
		_requiredMaskHeightTelemetry.store(a_required.height, std::memory_order_relaxed);
	}

	bool ScreenSpaceShadows::TryGetMaskExtents(
		render::Extent& a_required,
		render::Extent& a_allocation) const
	{
		const auto resolution = render::GetRenderResolution();
		if (!resolution.render.IsValid())
			return false;
		a_required = resolution.render;
		a_allocation = resolution.output;
		return true;
	}

	bool ScreenSpaceShadows::CreateWhiteFallback(
		ID3D11Device* a_device,
		render::Extent a_allocation)
	{
		if (!a_device || a_allocation.width == 0 || a_allocation.height == 0 || a_allocation.width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || a_allocation.height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || a_allocation.width > std::numeric_limits<std::size_t>::max() / a_allocation.height) {
			if (L->should_log(spdlog::level::err)) {
				CS_LOG_EVERY_MS(
					L,
					5000,
					spdlog::level::err,
					"Rejected invalid full-extent white SSS fallback allocation ({}x{}).",
					a_allocation.width,
					a_allocation.height);
			}
			return false;
		}

		const auto pixelCount =
			static_cast<std::size_t>(a_allocation.width) * a_allocation.height;
		std::vector<std::uint8_t> white;
		try {
			white.assign(
				pixelCount * 2,
				kWhiteR8Unorm);
		} catch (...) {
			if (L->should_log(spdlog::level::err)) {
				CS_LOG_EVERY_MS(
					L,
					5000,
					spdlog::level::err,
					"Failed to allocate CPU initialization bytes for the full-extent white SSS fallback ({}x{}).",
					a_allocation.width,
					a_allocation.height);
			}
			return false;
		}

		D3D11_TEXTURE2D_DESC textureDesc{};
		textureDesc.Width = a_allocation.width;
		textureDesc.Height = a_allocation.height;
		textureDesc.MipLevels = 1;
		textureDesc.ArraySize = 1;
		textureDesc.Format = DXGI_FORMAT_R8G8_UNORM;
		textureDesc.SampleDesc.Count = 1;
		textureDesc.Usage = D3D11_USAGE_IMMUTABLE;
		textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		D3D11_SUBRESOURCE_DATA initialData{};
		initialData.pSysMem = white.data();
		initialData.SysMemPitch = a_allocation.width * 2;
		initialData.SysMemSlicePitch =
			static_cast<UINT>(pixelCount * 2);

		winrt::com_ptr<ID3D11Texture2D> texture;
		if (FAILED(a_device->CreateTexture2D(
				&textureDesc,
				&initialData,
				texture.put()))) {
			if (L->should_log(spdlog::level::err)) {
				CS_LOG_EVERY_MS(
					L,
					5000,
					spdlog::level::err,
					"Failed to create the full-extent white SSS fallback texture ({}x{}).",
					a_allocation.width,
					a_allocation.height);
			}
			return false;
		}
		winrt::com_ptr<ID3D11ShaderResourceView> srv;
		if (FAILED(a_device->CreateShaderResourceView(
				texture.get(),
				nullptr,
				srv.put()))) {
			if (L->should_log(spdlog::level::err)) {
				CS_LOG_EVERY_MS(
					L,
					5000,
					spdlog::level::err,
					"Failed to create the full-extent white SSS fallback SRV ({}x{}).",
					a_allocation.width,
					a_allocation.height);
			}
			return false;
		}
		cs::render::annotation::SetName(
			texture.get(), "ScreenSpaceShadows/WhiteFallback.Texture");
		cs::render::annotation::SetName(
			srv.get(), "ScreenSpaceShadows/WhiteFallback.SRV");
		_whiteFallbackSRV = std::move(srv);
		_whiteFallbackExtent = a_allocation;
		return true;
	}

	bool ScreenSpaceShadows::EnsureWhiteFallback(
		ID3D11Device* a_device,
		render::Extent a_required,
		render::Extent a_allocation)
	{
		const bool needsAllocation =
			!_whiteFallbackSRV || _whiteFallbackExtent != a_allocation;
		if (!needsAllocation) {
			if (_whiteFallbackFailedExtent != a_allocation)
				_whiteFallbackFailedExtent.reset();
		} else if (_whiteFallbackFailedExtent != a_allocation) {
			_whiteFallbackAllocationAttempts.fetch_add(
				1,
				std::memory_order_relaxed);
			if (CreateWhiteFallback(a_device, a_allocation)) {
				_whiteFallbackFailedExtent.reset();
			} else {
				_whiteFallbackFailedExtent = a_allocation;
				_whiteFallbackAllocationFailures.fetch_add(
					1,
					std::memory_order_relaxed);
			}
		}
		const bool ready =
			_whiteFallbackSRV && Covers(_whiteFallbackExtent, a_required);
		_whiteFallbackFailureLatchedTelemetry.store(
			needsAllocation && _whiteFallbackFailedExtent == a_allocation,
			std::memory_order_relaxed);
		_whiteFallbackWidthTelemetry.store(
			_whiteFallbackExtent.width,
			std::memory_order_relaxed);
		_whiteFallbackHeightTelemetry.store(
			_whiteFallbackExtent.height,
			std::memory_order_relaxed);
		_whiteFallbackReady.store(ready, std::memory_order_release);
		return ready;
	}

	render::Extent ScreenSpaceShadows::PrepareFallback(ID3D11Device* a_device)
	{
		render::Extent required, allocation;
		if (a_device && TryGetMaskExtents(required, allocation))
			(void)EnsureWhiteFallback(a_device, required, allocation);
		PublishRequiredMaskExtent(required);
		return allocation;
	}

	void ScreenSpaceShadows::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		if (_deviceIdentity != a_device) {
			_deviceIdentity = a_device;
			_resourcesReady.store(false, std::memory_order_release);
			_whiteFallbackReady.store(false, std::memory_order_release);
			_maskBound.store(false, std::memory_order_relaxed);
			_resourceInitFailed = false;
			_realMaskReadyForDraw = false;
			_raymarchCB.reset();
			_localContactCB.reset();
			_maskTexture.reset();
			_localContactTexture.reset();
			_localContactTraceTexture.reset();
			_localContactDrawn = false;
			_pointBorderSampler = nullptr;
			_raymarch = {};
			_localContactTrace = {};
			_localContactBlur = {};
			_localContactRequested = false;
			_whiteFallbackSRV = nullptr;
			_allocWidth = 0;
			_allocHeight = 0;
			_requestedSampleCount = 0;
			_whiteFallbackExtent = {};
			_whiteFallbackFailedExtent.reset();
			// Sample counts track resolution; variants compile off-thread.
			_compiler = engine::CreateAsyncShaderVariantCompilationCache([](engine::ShaderVariantCompilationRequest a_request) {
				// FO4: upstream's R32_FLOAT declaration also serves canonical depth.
				std::vector<std::pair<const char*, const char*>> defines{ { "TERRAIN_BLENDING", "" } };
				for (const auto& [name, value] : a_request.defines)
					defines.emplace_back(name.c_str(), value.c_str());
				engine::ShaderVariantCompilationOutput output;
				const auto shader = cs::util::CompileComputeShader(a_request.owner, a_request.sourcePath.c_str(), defines);
				output.shader.copy_from(shader.get());
				if (!shader)
					output.error = "compile failed; see the shader log";
				return output;
			});
		}
		if (IsPresetOnly())
			return;
		PrepareFallback(a_device);
		(void)EnsureResources();
	}

	void ScreenSpaceShadows::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		// Refreshed after the prepass bind; a stock slot would read stale shadows.
		a_fo4.EnabledScreenSpaceShadows = _maskBound.load(std::memory_order_relaxed) ? (Lighting().shadows.value_or(false) ? (Lighting().firstPersonShadows ? 7u : 3u) : 1u) : 0u;
	}

	bool ScreenSpaceShadows::EnsureResources()
	{
		if (_resourcesReady.load(std::memory_order_acquire)) {
			return true;
		}
		if (_resourceInitFailed) {
			return false;
		}

		auto* device = cs::util::GetD3DDevice();
		if (!device) {
			return false;
		}

		try {
			_raymarchCB = std::make_unique<cs::buffer::ConstantBuffer>(
				cs::buffer::ConstantBufferDesc<RaymarchCB>());
			_raymarchCB->SetName("ScreenSpaceShadows/RaymarchConstants.Buffer");
			_localContactCB = std::make_unique<cs::buffer::ConstantBuffer>(
				cs::buffer::ConstantBufferDesc<LocalContactCB>());
			_localContactCB->SetName("ScreenSpaceShadows/LocalContactConstants.Buffer");

			D3D11_SAMPLER_DESC samplerDesc{};
			samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
			samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
			samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
			samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
			samplerDesc.MaxAnisotropy = 1;
			samplerDesc.BorderColor[0] = kFarDepthValue;
			samplerDesc.BorderColor[1] = kFarDepthValue;
			samplerDesc.BorderColor[2] = kFarDepthValue;
			samplerDesc.BorderColor[3] = kFarDepthValue;
			samplerDesc.MinLOD = 0.0f;
			samplerDesc.MaxLOD = FLT_MAX;
			DX::ThrowIfFailed(device->CreateSamplerState(&samplerDesc, _pointBorderSampler.put()));
			cs::render::annotation::SetName(
				_pointBorderSampler.get(), "ScreenSpaceShadows/PointBorder.Sampler");

			render::Extent required;
			render::Extent allocation;
			if (!TryGetMaskExtents(required, allocation)) {
				throw std::runtime_error("graphics state has no screen dimensions");
			}
			CreateShadowTextures(allocation.width, allocation.height);
			_resourcesReady.store(true, std::memory_order_release);
			L->info("Resources ready ({}x{}).", _allocWidth, _allocHeight);
			return true;
		} catch (const std::exception& e) {
			_resourceInitFailed = true;
			_pointBorderSampler = nullptr;
			_maskTexture.reset();
			_raymarchCB.reset();
			_allocWidth = 0;
			_allocHeight = 0;
			L->error("Resource creation failed: {}", e.what());
			return false;
		} catch (...) {
			_resourceInitFailed = true;
			_pointBorderSampler = nullptr;
			_maskTexture.reset();
			_raymarchCB.reset();
			_allocWidth = 0;
			_allocHeight = 0;
			L->error("Resource creation failed.");
			return false;
		}
	}

	std::uint32_t ScreenSpaceShadows::GetScaledSampleCount() const
	{
		const auto resolution = render::GetRenderResolution();
		if (!resolution.render.IsValid()) {
			return sss_math::kMinSampleCount;
		}
		const auto& pass = Lighting();
		const auto count = pass.shadows.value_or(false) && pass.shadowQuality >= 0 ?
		                       static_cast<std::uint32_t>(3 - pass.shadowQuality) :
		                       _settings.SampleCount;
		return sss_math::ScaleSampleCount(count,
			static_cast<float>(resolution.render.width), static_cast<float>(resolution.render.height));
	}

	ID3D11ComputeShader* ScreenSpaceShadows::GetComputeRaymarch()
	{
		if (!_compiler)
			return nullptr;
		const auto scaledSampleCount = GetScaledSampleCount();
		if (scaledSampleCount != _requestedSampleCount) {
			_requestedSampleCount = scaledSampleCount;
			RequestShader(_raymarch, "ScreenSpaceShadows/Raymarch.CS", kRaymarchPath, { { "SAMPLE_COUNT", std::to_string(scaledSampleCount) } });
		}
		return AcquireShader(_raymarch);
	}

	void ScreenSpaceShadows::RequestShader(AsyncComputeShader& a_shader, std::string a_name, const wchar_t* a_path,
		std::vector<std::pair<std::string, std::string>> a_defines)
	{
		a_shader.pending = _compiler->Request({ .sourcePath = a_path,
			.profile = "cs_5_0",
			.stage = engine::ShaderStage::kCompute,
			.defines = std::move(a_defines),
			.owner = std::move(a_name) });
	}

	ID3D11ComputeShader* ScreenSpaceShadows::AcquireShader(AsyncComputeShader& a_shader)
	{
		if (a_shader.pending && a_shader.pending->GetState() != engine::ShaderVariantCompilationState::kPending) {
			if (const auto shader = a_shader.pending->Acquire())
				a_shader.shader = shader.try_as<ID3D11ComputeShader>();
			else
				L->error("Compute shader failed: {}", a_shader.pending->GetError());
			a_shader.pending.reset();
		}
		return a_shader.shader.get();
	}

	void ScreenSpaceShadows::OnPreDeferredLights()
	{
		_realMaskReadyForDraw = false;
		_dispatchedLastFrame.store(0, std::memory_order_relaxed);
		if (!IsEnabled())
			return;
		const auto allocation = PrepareFallback(cs::util::GetD3DDevice());
		if (!allocation.IsValid() || !EnsureResources())
			return;

		auto* rendererData = RE::BSGraphics::GetRendererData();
		if (!rendererData) {
			return;
		}
		auto* context = reinterpret_cast<ID3D11DeviceContext*>(rendererData->context);
		if (!context) {
			return;
		}

		const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		if (allocation.width != _allocWidth || allocation.height != _allocHeight) {
			try {
				CreateShadowTextures(
					allocation.width,
					allocation.height);
			} catch (const std::exception& e) {
				CS_LOG_EVERY_MS(L, 2000, spdlog::level::warn, "Mask resize failed: {}", e.what());
				return;
			} catch (...) {
				CS_LOG_EVERY_MS(L, 2000, spdlog::level::warn, "Mask resize failed.");
				return;
			}
		}
		const render::Extent realExtent{
			_allocWidth,
			_allocHeight
		};
		if (_maskTexture && _maskTexture->uav && Covers(realExtent, _requiredMaskExtent)) {
			cs::render::annotation::ScopedEvent annotationScope(
				"ScreenSpaceShadows::ClearMask");
			context->ClearUnorderedAccessViewFloat(
				_maskTexture->uav.get(),
				white);
			_realMaskReadyForDraw = true;
		}
		if (!_realMaskReadyForDraw)
			return;

		auto* shader = cs::engine::IsFullSky() ? GetComputeRaymarch() : nullptr;

		float sx = 0.0f;
		float sy = 0.0f;
		float sz = 0.0f;
		if (shader && cs::engine::TryGetSceneSunDirectionWS(sx, sy, sz)) {
			// FO4: canonical depth puts first-person casters in the world projection.
			auto* depthSRV = cs::render::GetCanonicalSceneDepthSRV();
			if (depthSRV && _raymarchCB && _pointBorderSampler) {
				const auto resolution = render::GetRenderResolution();
				int viewportSize[2] = {
					static_cast<int>(resolution.render.width),
					static_cast<int>(resolution.render.height)
				};

				if (viewportSize[0] > 0 && viewportSize[1] > 0) {
					cs::render::annotation::ScopedEvent annotationScope(
						"ScreenSpaceShadows::Raymarch");
					cs::engine::ComputeOMScope scope(context);

					const auto sceneCamera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
					if (!sceneCamera) {
						return;
					}
					// FO4: sun row zero propagates light; Bend projects the toward-light direction.
					DirectX::XMVECTOR sunDir = DirectX::XMVectorSet(-sx, -sy, -sz, 0.0f);
					DirectX::XMMATRIX vp = DirectX::XMLoadFloat4x4(&sceneCamera->ViewProjection);
					DirectX::XMVECTOR clip = DirectX::XMVector4Transform(sunDir, vp);
					float lightProj[4] = {
						DirectX::XMVectorGetX(clip),
						DirectX::XMVectorGetY(clip),
						DirectX::XMVectorGetZ(clip),
						DirectX::XMVectorGetW(clip)
					};

					int minBounds[2] = { 0, 0 };
					int maxBounds[2] = { viewportSize[0], viewportSize[1] };
					auto dispatchList = Bend::BuildDispatchList(lightProj, viewportSize, minBounds, maxBounds);

					_sunX.store(sx, std::memory_order_relaxed);
					_sunY.store(sy, std::memory_order_relaxed);
					_sunZ.store(sz, std::memory_order_relaxed);
					_lightX.store(dispatchList.LightCoordinate_Shader[0], std::memory_order_relaxed);
					_lightY.store(dispatchList.LightCoordinate_Shader[1], std::memory_order_relaxed);
					_clipW.store(lightProj[3], std::memory_order_relaxed);

					// Bend handles both sun directions; degenerate frames stay lit.
					{
						ID3D11ShaderResourceView* srvs[1] = { depthSRV };
						ID3D11UnorderedAccessView* uavs[1] = { _maskTexture->uav.get() };
						ID3D11SamplerState* samplers[1] = { _pointBorderSampler.get() };
						ID3D11Buffer* buffers[1] = { _raymarchCB->CB() };
						context->CSSetShaderResources(0, 1, srvs);
						context->CSSetSamplers(0, 1, samplers);
						context->CSSetConstantBuffers(1, 1, buffers);
						context->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
						context->CSSetShader(shader, nullptr, 0);

						for (int i = 0; i < dispatchList.DispatchCount; ++i) {
							const auto& dispatch = dispatchList.Dispatch[i];
							RaymarchCB cb{};
							std::copy_n(dispatchList.LightCoordinate_Shader, 4, cb.LightCoordinate);
							std::copy_n(dispatch.WaveOffset_Shader, 2, cb.WaveOffset);
							cb.FarDepthValue = kFarDepthValue;
							cb.NearDepthValue = kNearDepthValue;
							cb.InvDepthTextureSize[0] = 1.0f / static_cast<float>(viewportSize[0]);
							cb.InvDepthTextureSize[1] = 1.0f / static_cast<float>(viewportSize[1]);
							cb.DynamicRes[0] = resolution.widthRatio;
							cb.DynamicRes[1] = resolution.heightRatio;
							cb.settings = { .SurfaceThickness = _settings.SurfaceThickness,
								.BilinearThreshold = _settings.BilinearThreshold,
								.ShadowContrast = _settings.ShadowContrast,
								.SampleCount = _settings.SampleCount };
							_raymarchCB->Update(cb);
							context->Dispatch(
								static_cast<UINT>(dispatch.WaveCount[0]),
								static_cast<UINT>(dispatch.WaveCount[1]),
								static_cast<UINT>(dispatch.WaveCount[2]));
							_dispatchedLastFrame.fetch_add(1, std::memory_order_relaxed);
						}

						ID3D11ShaderResourceView* nullSRVs[1] = { nullptr };
						ID3D11UnorderedAccessView* nullUAVs[1] = { nullptr };
						ID3D11SamplerState* nullSamplers[1] = { nullptr };
						ID3D11Buffer* nullBuffers[1] = { nullptr };
						context->CSSetShaderResources(0, 1, nullSRVs);
						context->CSSetUnorderedAccessViews(0, 1, nullUAVs, nullptr);
						context->CSSetShader(nullptr, nullptr, 0);
						context->CSSetSamplers(0, 1, nullSamplers);
						context->CSSetConstantBuffers(1, 1, nullBuffers);
					}
				}
			}
		}
	}

	void ScreenSpaceShadows::FillContactLights(LocalContactCB& a_data, std::span<const light_limit_fix::ContactLight> a_lights)
	{
		constexpr float kRange = 0.5f;  // Mirrors RANGE in LocalContactCS.hlsl.

		struct Candidate
		{
			const light_limit_fix::ContactLight* light;
			float distance;
		};
		std::vector<Candidate> candidates;
		candidates.reserve(a_lights.size());
		for (const auto& light : a_lights)
			candidates.push_back({ &light, std::hypot(light.position.x, light.position.y, light.position.z) });

		// Fade the farthest before they drop; unseen lights keep the cutoff stable.
		float cutoff = FLT_MAX;
		if (candidates.size() > kMaxContactLights) {
			std::ranges::nth_element(candidates, candidates.begin() + kMaxContactLights, {}, &Candidate::distance);
			cutoff = candidates[kMaxContactLights].distance;
			candidates.resize(kMaxContactLights);
		}
		// Rays are dealt out in list order, and the engine reorders its lights.
		std::ranges::sort(candidates, {}, [](const Candidate& a_candidate) {
			const auto& position = a_candidate.light->position;
			return std::tuple(position.x, position.y, position.z);
		});
		for (const auto& [light, distance] : candidates) {
			const float range = kRange * light->radius;
			// FO4: the engine's own light cull replaces upstream's frustum test.
			if (!light->inView || distance - light->radius >= kContactMaxDistance)
				continue;
			a_data.Lights[a_data.LightCount++] = { .Position = light->position,
				.InvRange = 1.0f / range,
				.Intensity = light->intensity,
				.Strength = std::clamp(4.0f * (1.0f - distance / cutoff), 0.0f, 1.0f),
				// A third of a meter for a candle, twice that for a forge.
				.Reach = std::clamp(light->radius * (24.0f / 256.0f), 24.0f, 48.0f) };
		}
	}

	void ScreenSpaceShadows::DrawLocalContactShadows()
	{
		_localContactDrawn.store(false, std::memory_order_relaxed);
		_localContactLights.store(0, std::memory_order_relaxed);
		if (!IsEnabled() || !_settings.LocalContactEnable || !_realMaskReadyForDraw || !_compiler)
			return;
		const auto lights = LightLimitFix::GetSingleton()->GetContactLights();
		auto* context = cs::engine::GetImmediateContext();
		auto* depthSRV = cs::render::GetCanonicalSceneDepthSRV();
		if (!lights || !context || !depthSRV)
			return;
		if (!std::exchange(_localContactRequested, true)) {
			RequestShader(_localContactTrace, "ScreenSpaceShadows/LocalContactTrace.CS", kLocalContactPath, {});
			RequestShader(_localContactBlur, "ScreenSpaceShadows/LocalContactBlur.CS", kLocalContactPath, { { "BLUR", "" } });
		}
		auto* trace = AcquireShader(_localContactTrace);
		auto* blur = AcquireShader(_localContactBlur);
		if (!trace || !blur)
			return;

		cs::render::annotation::ScopedEvent annotationScope("ScreenSpaceShadows::LocalContact");
		LocalContactCB data{};
		FillContactLights(data, *lights);
		if (!data.LightCount) {
			// Stays bound, so the face term does not switch off for untraced lights.
			constexpr float kUnoccluded[4]{};
			context->ClearUnorderedAccessViewFloat(_localContactTexture->uav.get(), kUnoccluded);
			_localContactDrawn.store(true, std::memory_order_relaxed);
			return;
		}

		cs::engine::ComputeOMScope scope(context, 2, 0, 1, 2);
		cs::render::ScopedComputeSharedDataBinding substrate(context);
		if (!substrate.IsActive())
			return;
		const auto resolution = render::GetRenderResolution();
		const auto sizeX = (std::min)((resolution.render.width + 1) / 2, _localContactTexture->desc.Width);
		const auto sizeY = (std::min)((resolution.render.height + 1) / 2, _localContactTexture->desc.Height);
		data.FullSize[0] = static_cast<float>(resolution.output.width);
		data.FullSize[1] = static_cast<float>(resolution.output.height);
		data.OutputSize[0] = static_cast<float>(sizeX);
		data.OutputSize[1] = static_cast<float>(sizeY);
		data.Strength = _settings.LocalContactStrength;
		_localContactCB->Update(data);

		auto* buffer = _localContactCB->CB();
		context->CSSetConstantBuffers(1, 1, &buffer);
		context->CSSetShaderResources(0, 1, &depthSRV);
		auto* uav = _localContactTraceTexture->uav.get();
		context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
		context->CSSetShader(trace, nullptr, 0);
		context->Dispatch(((sizeX + 1) / 2 + 7) / 8, ((sizeY + 1) / 2 + 7) / 8, 1);  // quarter resolution

		uav = _localContactTexture->uav.get();
		context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
		auto* traceSRV = _localContactTraceTexture->srv.get();
		context->CSSetShaderResources(1, 1, &traceSRV);
		context->CSSetShader(blur, nullptr, 0);
		context->Dispatch((sizeX + 7) / 8, (sizeY + 7) / 8, 1);
		_localContactLights.store(data.LightCount, std::memory_order_relaxed);
		_localContactDrawn.store(true, std::memory_order_relaxed);
	}

	void ScreenSpaceShadows::BindLocalContact(ID3D11DeviceContext* a_context) const
	{
		ID3D11ShaderResourceView* view = _localContactDrawn.load(std::memory_order_relaxed) ? _localContactTexture->srv.get() : nullptr;
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kScreenSpaceShadowsSlot.last(), 1, &view);
	}

	void ScreenSpaceShadows::Prepass()
	{
		auto* context = cs::engine::GetImmediateContext();
		if (!context || !IsEnabled()) {
			_realMaskReadyForDraw = false;
			_dispatchedLastFrame.store(0, std::memory_order_relaxed);
			if (!_maskBound.exchange(false, std::memory_order_relaxed) || !context)
				return;
			// Leave another renderer's replacement alone when we release t45.
			constexpr auto slot = cs::render::kScreenSpaceShadowsSlot.first;
			winrt::com_ptr<ID3D11ShaderResourceView> bound;
			context->PSGetShaderResources(slot, 1, bound.put());
			if (bound && (bound.get() == _whiteFallbackSRV.get() || (_maskTexture && bound.get() == _maskTexture->srv.get()))) {
				ID3D11ShaderResourceView* empty = nullptr;
				cs::engine::BindFrameShaderResources(context, cs::engine::ShaderStage::kPixel, slot, 1, &empty);
			}
			return;
		}
		// b7 is refreshed after the prepass, before the first raymarch can
		// allocate the real mask. A disabled interval may also include a resize.
		if (!_maskBound.load(std::memory_order_relaxed))
			PrepareFallback(cs::util::GetD3DDevice());
		BindShadowMask(context);
	}

	void ScreenSpaceShadows::BindShadowMask(
		ID3D11DeviceContext* a_context)
	{
		auto* fallback = Covers(_whiteFallbackExtent, _requiredMaskExtent) ? _whiteFallbackSRV.get() : nullptr;
		auto* selected = _realMaskReadyForDraw && _maskTexture && _maskTexture->srv &&
		                         Covers({ _allocWidth, _allocHeight }, _requiredMaskExtent) ?
		                     _maskTexture->srv.get() :
		                     fallback;
		if (!selected) {
			_maskBound.store(false, std::memory_order_relaxed);
			return;
		}
		const auto bind = [&](ID3D11ShaderResourceView* a_view) {
			cs::engine::BindFrameShaderResources(a_context, cs::engine::ShaderStage::kPixel, cs::render::kScreenSpaceShadowsSlot.first, 1, &a_view);
			winrt::com_ptr<ID3D11ShaderResourceView> actual;
			a_context->PSGetShaderResources(cs::render::kScreenSpaceShadowsSlot.first, 1, actual.put());
			return actual.get() == a_view;
		};
		_maskBound.store(
			bind(selected) || (selected != fallback && fallback && bind(fallback)),
			std::memory_order_relaxed);
	}

	void ScreenSpaceShadows::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("resources_ready", _resourcesReady.load(std::memory_order_acquire))
			.Field("white_fallback_ready", _whiteFallbackReady.load(std::memory_order_acquire))
			.Field(
				"white_fallback_allocation_attempts",
				static_cast<std::int64_t>(
					_whiteFallbackAllocationAttempts.load(
						std::memory_order_relaxed)))
			.Field(
				"white_fallback_allocation_failures",
				static_cast<std::int64_t>(
					_whiteFallbackAllocationFailures.load(
						std::memory_order_relaxed)))
			.Field(
				"white_fallback_failure_latched",
				_whiteFallbackFailureLatchedTelemetry.load(
					std::memory_order_relaxed))
			.Field(
				"white_fallback_stock_latched",
				_whiteFallbackFailureLatchedTelemetry.load(
					std::memory_order_relaxed) &&
					!_whiteFallbackReady.load(
						std::memory_order_acquire))
			.Field("mask_bound", _maskBound.load(std::memory_order_relaxed))
			.Field("local_contact_bound", _localContactDrawn.load(std::memory_order_relaxed))
			.Field("local_contact_lights", static_cast<std::int64_t>(_localContactLights.load(std::memory_order_relaxed)))
			.Field("dispatches", static_cast<std::int64_t>(_dispatchedLastFrame.load(std::memory_order_relaxed)))
			.Dimensions("mask", _allocWidth, _allocHeight)
			.Dimensions(
				"required_extent",
				_requiredMaskWidthTelemetry.load(std::memory_order_relaxed),
				_requiredMaskHeightTelemetry.load(std::memory_order_relaxed))
			.Dimensions(
				"white_fallback",
				_whiteFallbackWidthTelemetry.load(std::memory_order_relaxed),
				_whiteFallbackHeightTelemetry.load(std::memory_order_relaxed))
			.Field("sun_x", static_cast<double>(_sunX.load(std::memory_order_relaxed)))
			.Field("sun_y", static_cast<double>(_sunY.load(std::memory_order_relaxed)))
			.Field("sun_z", static_cast<double>(_sunZ.load(std::memory_order_relaxed)))
			.Field("light_x", static_cast<double>(_lightX.load(std::memory_order_relaxed)))
			.Field("light_y", static_cast<double>(_lightY.load(std::memory_order_relaxed)))
			.Field("clip_w", static_cast<double>(_clipW.load(std::memory_order_relaxed)));
	}

	void ScreenSpaceShadows::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "sss-general", { .title = "General" } }; section) {
			field(&Settings::SurfaceThickness, { .label = "Surface thickness" });
			field(&Settings::BilinearThreshold, { .label = "Bilinear threshold" });
			field(&Settings::ShadowContrast, { .label = "Shadow contrast" });
			field(&Settings::SampleCount, { .label = "Sample count multiplier" });
		}
		if (const ui::Section section{ "sss-local-contact", { .title = "Local Light Contact Shadows" } }; section) {
			field(&Settings::LocalContactEnable, { .label = "Enable Local Light Contact Shadows" });
			const ui::Disabled off{ !field.Values().LocalContactEnable };
			field(&Settings::LocalContactStrength, { .label = "Strength" });
		}
	}

	namespace
	{
		cs::AutoRegister<ScreenSpaceShadows> _autoRegister;
	}
}
