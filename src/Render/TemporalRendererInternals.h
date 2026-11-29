#pragma once
#include "Render/RenderExtents.h"

#include "Render/TemporalRenderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <REX/TScopeExit.h>
#include <toml++/toml.hpp>

#include "Log.h"
#include "LogThrottle.h"
#include "ProviderOutputPreview.h"
#include "Render/Annotation.h"
#include "Render/ComputeScope.h"
#include "Render/Engine.h"
#include "Render/RendererContext.h"
#include "Render/SwapChainHook.h"
#include "Render/TemporalPipeline.h"
#include "Render/TemporalPresentation.h"
#include "Settings/FeatureConfig.h"
#include "Telemetry/Telemetry.h"
#include "UpscalingAnchors.h"
#include "Utils/CSUtil.h"

namespace cs::features
{
	[[nodiscard]] inline bool PublishUpscalingOutput(
		ID3D11DeviceContext* a_context,
		ID3D11Resource* a_frameBuffer,
		ID3D11Resource* a_providerOutput,
		bool a_providerSucceeded) noexcept
	{
		if (!a_providerSucceeded || !a_context || !a_frameBuffer || !a_providerOutput ||
			a_frameBuffer == a_providerOutput) {
			return false;
		}

		cs::render::annotation::ScopedEvent annotationScope(
			"Upscaling::PublishOutput");
		cs::engine::CopyResourcePreservingOM(a_context, a_frameBuffer, a_providerOutput);
		return true;
	}
}

namespace cs::render::renderer_detail
{
	using namespace cs::features;

	// One extra texel keeps the bilinear footprint at the render edge in the copy.
	inline void CopyRenderRegion(ID3D11DeviceContext* a_context, ID3D11Texture2D* a_destination,
		ID3D11Texture2D* a_source, std::uint32_t a_width, std::uint32_t a_height)
	{
		D3D11_TEXTURE2D_DESC desc{};
		a_source->GetDesc(&desc);
		const D3D11_BOX box{ 0, 0, 0, (std::min)(a_width + 1, desc.Width), (std::min)(a_height + 1, desc.Height), 1 };
		a_context->CopySubresourceRegion(a_destination, 0, 0, 0, 0, a_source, 0, &box);
	}

	inline auto* L = cs::log::Get("cs.feature.upscaling");

	constexpr const wchar_t* kEncodeTexturesPath = L"Data\\Shaders\\FO4\\Upscaling\\EncodeTexturesCS.hlsl";
	constexpr const wchar_t* kReactiveMaskPath = L"Data\\Shaders\\FO4\\Upscaling\\ReactiveMaskCS.hlsl";
	constexpr const wchar_t* kSanitizeColorPath = L"Data\\Shaders\\FO4\\Upscaling\\SanitizeColorCS.hlsl";
	constexpr const wchar_t* kDepthRefractionUpscalePath = L"Data\\Shaders\\FO4\\Upscaling\\DepthRefractionUpscalePS.hlsl";
	constexpr const wchar_t* kChainInputsUpscalePath = L"Data\\Shaders\\FO4\\Upscaling\\ChainInputsUpscalePS.hlsl";
	constexpr const wchar_t* kUpscaleVSPath = L"Data\\Shaders\\FO4\\Upscaling\\UpscaleVS.hlsl";
	constexpr const wchar_t* kSpatialFallbackPath =
		L"Data\\Shaders\\Upscaling\\SpatialFallbackPS.hlsl";
	constexpr const wchar_t* kCopyDepthForFrameGenerationPath =
		L"Data\\Shaders\\FrameGeneration\\CopyDepthForFrameGenerationCS.hlsl";

	// kMain is the pre-tonemap scene color and the post-alpha first-person source.
	constexpr auto kSceneColorTarget = RE::BSGraphics::RenderTargetID::kMain;
	constexpr auto kPreAlphaColorTarget = RE::BSGraphics::RenderTargetID::kMainCopy;
	constexpr auto kMotionVectorTarget = RE::BSGraphics::RenderTargetID::kGBufferMotionVectors;
	// Alpha is the material class: Pip-Boy for ISHDR, water is 2 and 3.
	constexpr auto kMaterialClassTarget = RE::BSGraphics::RenderTargetID::kGBufferAmbient;
	// ISVatsTarget reads the VATS coverage mask as its Mask texture.
	constexpr auto kVatsMaskTarget = RE::BSGraphics::RenderTargetID::kMenuBackground;
	constexpr auto kRefractionNormalTarget = RE::BSGraphics::RenderTargetID::kRefractionNormals;

	inline std::string_view UpscaleMethodName(TemporalRenderer::UpscaleMethod a_method) noexcept
	{
		// Renderer telemetry historically names disabled super resolution "None".
		return a_method == TemporalRenderer::UpscaleMethod::kNone ?
		           "None" :
		           temporal::presentation::Name(a_method);
	}

	inline std::string_view QualityModeName(std::uint32_t a_mode) noexcept
	{
		switch (a_mode) {
		case 0:
			return "Native AA";
		case 1:
			return "Quality";
		case 2:
			return "Balanced";
		case 3:
			return "Performance";
		case 4:
			return "Ultra Performance";
		default:
			return "Unknown";
		}
	}

	inline bool TryDescribeTextureView(
		ID3D11ShaderResourceView* a_view,
		D3D11_TEXTURE2D_DESC& a_desc) noexcept
	{
		if (!a_view) {
			return false;
		}

		winrt::com_ptr<ID3D11Resource> resource;
		a_view->GetResource(resource.put());
		winrt::com_ptr<ID3D11Texture2D> texture;
		if (!resource ||
			FAILED(resource->QueryInterface(IID_PPV_ARGS(texture.put())))) {
			return false;
		}
		texture->GetDesc(&a_desc);
		return a_desc.Width > 0 && a_desc.Height > 0;
	}

	inline std::int32_t GetJitterPhaseCount(std::int32_t a_renderWidth, std::int32_t a_displayWidth)
	{
		return static_cast<std::int32_t>(
			8.0f * std::pow(static_cast<float>(a_displayWidth) / a_renderWidth, 2.0f));
	}

	inline float Halton(std::int32_t a_index, std::int32_t a_base)
	{
		float fraction = 1.0f;
		float result = 0.0f;
		for (auto index = a_index; index > 0; index /= a_base) {
			fraction /= static_cast<float>(a_base);
			result += fraction * static_cast<float>(index % a_base);
		}
		return result;
	}

	inline void GetJitterOffset(
		float& a_outX,
		float& a_outY,
		std::int32_t a_index,
		std::int32_t a_phaseCount)
	{
		const auto sequenceIndex = (a_index % a_phaseCount) + 1;
		a_outX = Halton(sequenceIndex, 2) - 0.5f;
		a_outY = Halton(sequenceIndex, 3) - 0.5f;
	}

	inline float CalculateMipBias(float a_renderWidth, float a_screenWidth, bool a_isDLSS)
	{
		if (a_screenWidth <= 0.0f || a_renderWidth <= 0.0f) {
			return 0.0f;
		}
		return std::log2(a_renderWidth / a_screenWidth) - (a_isDLSS ? 1.0f : 0.0f);
	}

	inline void ForceViewportToRenderTargetDimensions()
	{
		// Null until InitD3D finishes; the engine dereferences it.
		if (!cs::engine::GetActiveContext()) {
			return;
		}
		RE::BSGraphics::RenderTargetManager::SetCurrentViewportForceToRenderTargetDimensions();
	}

	// ImageSpaceEffectTemporalAA::IsActive reads the graphics state's TAA flag.
	inline void SetTemporalEnabled(bool a_enabled)
	{
		if (auto* state = cs::engine::GetGraphicsState()) {
			state->SetTAAState(a_enabled ? RE::BSGraphics::TAA_STATE::kEnabled : RE::BSGraphics::TAA_STATE::kDisabled);
		}
	}

	// Engine thunks quarantine faults instead of unwinding through engine frames.
	template <class Fn>
	inline void GuardedThunkBody(const char* a_where, Fn&& a_fn) noexcept
	{
		try {
			a_fn();
			return;
		} catch (const std::exception& e) {
			CS_LOG_EVERY_MS(L, 2000, spdlog::level::err, "{} failed: {}", a_where, e.what());
		} catch (...) {
			CS_LOG_EVERY_MS(L, 2000, spdlog::level::err, "{} failed", a_where);
		}
		TemporalRenderer::GetSingleton()->QuarantineAfterException(a_where);
	}

	inline bool ViewReferencesTexture(
		ID3D11ShaderResourceView* a_view,
		ID3D11Texture2D* a_texture) noexcept
	{
		if (!a_view || !a_texture) {
			return false;
		}
		winrt::com_ptr<ID3D11Resource> resource;
		a_view->GetResource(resource.put());
		return resource.get() == a_texture;
	}

	inline bool HaveMatchingCopyContract(
		ID3D11Texture2D* a_left,
		ID3D11Texture2D* a_right) noexcept
	{
		if (!a_left || !a_right || a_left == a_right) {
			return false;
		}
		D3D11_TEXTURE2D_DESC left{};
		D3D11_TEXTURE2D_DESC right{};
		a_left->GetDesc(&left);
		a_right->GetDesc(&right);
		return left.Width == right.Width &&
		       left.Height == right.Height &&
		       left.MipLevels == right.MipLevels &&
		       left.ArraySize == right.ArraySize &&
		       left.Format == right.Format &&
		       left.SampleDesc.Count == right.SampleDesc.Count &&
		       left.SampleDesc.Quality == right.SampleDesc.Quality;
	}

	inline bool HaveSameTextureDescription(
		const D3D11_TEXTURE2D_DESC& a_left,
		const D3D11_TEXTURE2D_DESC& a_right) noexcept
	{
		return a_left.Width == a_right.Width &&
		       a_left.Height == a_right.Height &&
		       a_left.MipLevels == a_right.MipLevels &&
		       a_left.ArraySize == a_right.ArraySize &&
		       a_left.Format == a_right.Format &&
		       a_left.SampleDesc.Count == a_right.SampleDesc.Count &&
		       a_left.SampleDesc.Quality == a_right.SampleDesc.Quality &&
		       a_left.Usage == a_right.Usage &&
		       a_left.BindFlags == a_right.BindFlags &&
		       a_left.CPUAccessFlags == a_right.CPUAccessFlags &&
		       a_left.MiscFlags == a_right.MiscFlags;
	}

	inline bool HasSceneColorContract(const D3D11_TEXTURE2D_DESC& a_desc) noexcept
	{
		return a_desc.Width > 0 &&
		       a_desc.Height > 0 &&
		       a_desc.MipLevels == 1 &&
		       a_desc.ArraySize == 1 &&
		       a_desc.Format == DXGI_FORMAT_R11G11B10_FLOAT &&
		       a_desc.SampleDesc.Count == 1 &&
		       a_desc.SampleDesc.Quality == 0;
	}

	// The pre-tonemap scene color the imagespace chain consumes.
	inline bool TryGetSceneColorTexture(
		winrt::com_ptr<ID3D11Texture2D>& a_texture,
		D3D11_TEXTURE2D_DESC& a_desc) noexcept
	{
		auto* texture = cs::engine::GetRenderTargetTexture(kSceneColorTarget);
		if (!texture) {
			return false;
		}
		a_texture.copy_from(texture);
		a_texture->GetDesc(&a_desc);
		return true;
	}

	inline bool TryGetFrameBufferTexture(
		winrt::com_ptr<ID3D11Texture2D>& a_texture,
		D3D11_TEXTURE2D_DESC& a_desc) noexcept
	{
		auto* rtv = cs::engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		if (!rtv) {
			return false;
		}

		winrt::com_ptr<ID3D11Resource> resource;
		rtv->GetResource(resource.put());
		if (!resource || FAILED(resource->QueryInterface(IID_PPV_ARGS(a_texture.put())))) {
			return false;
		}

		a_texture->GetDesc(&a_desc);
		return true;
	}

	inline bool MatchesTextureContract(
		const cs::buffer::Texture2D* a_texture,
		const D3D11_TEXTURE2D_DESC& a_frameBufferDesc,
		DXGI_FORMAT a_format) noexcept
	{
		if (!a_texture || !a_texture->resource || !a_texture->srv || !a_texture->uav) {
			return false;
		}

		const auto& desc = a_texture->desc;
		return desc.Width == a_frameBufferDesc.Width &&
		       desc.Height == a_frameBufferDesc.Height &&
		       desc.MipLevels == 1 &&
		       desc.ArraySize == 1 &&
		       desc.Format == a_format &&
		       desc.SampleDesc.Count == 1 &&
		       desc.SampleDesc.Quality == 0;
	}

	inline std::uint64_t GetEngineFrame() noexcept
	{
		return cs::engine::GetFrameCount();
	}

}
