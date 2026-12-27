#include "Render/Raytracing/SceneComposite.h"

#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/Raytracing/EngineTargets.h"
#include "Render/Raytracing/Runtime.h"
#include "Render/RendererContext.h"
#include "Render/ScopedContextState.h"
#include "World/Sky.h"

namespace cs::render::raytracing
{
	namespace
	{
		std::uint32_t Groups(std::uint32_t a_size) { return (a_size + 7u) / 8u; }

		// Matches SceneComposite.hlsli's PassCB; the fog block matches FO4Fog::Params.
		struct PassConstants
		{
			std::uint32_t traceExtent[2];
			std::uint32_t fogEnabled;
			std::uint32_t pad;
			DirectX::XMFLOAT4X4 clipToCameraRelative;
			DirectX::XMFLOAT4 cameraRelative;
			DirectX::XMFLOAT4 distanceAndLowHeightRamps;
			DirectX::XMFLOAT4 color[4];
			DirectX::XMFLOAT4 heightRamps;
			DirectX::XMFLOAT4 sunDirection;
			DirectX::XMFLOAT4 sunColor;
		};
		static_assert(sizeof(PassConstants) % 16 == 0);

		// The deferred composite's sun glare power (BSDFCompositeShader::SetupGeometry).
		constexpr float kSunGlarePower = 8.0f;

		// The engine's cb12 fog block, as the per-frame constant writer packs it from State::fogState.
		void PackFog(const RE::BSGraphics::FogStateType& a_fog, PassConstants& a_constants)
		{
			float nearDistance = a_fog.rangeData.x;
			float farDistance = a_fog.rangeData.y;
			if (nearDistance == 0.0f && farDistance == 0.0f) {
				nearDistance = 1.0e8f;
				farDistance = 1.0e9f;
			}
			const auto ramp = [](float a_mid, float a_range) {
				float low = a_mid - a_range;
				float high = a_mid + a_range;
				if (low == 0.0f && high == 0.0f) {
					low = 1.0e8f;
					high = 1.0e9f;
				}
				return std::pair{ low, high };
			};
			const auto [lowLow, lowHigh] = ramp(a_fog.highLowRangeData.x, a_fog.highLowRangeData.y);
			const auto [highLow, highHigh] = ramp(a_fog.highLowRangeData.z, a_fog.highLowRangeData.w);
			const float distanceScale = 1.0f / (farDistance - nearDistance);
			const float lowScale = 1.0f / (lowHigh - lowLow);
			const float highScale = 1.0f / (highHigh - highLow);
			a_constants.distanceAndLowHeightRamps = { distanceScale, lowScale, nearDistance * distanceScale, lowLow * lowScale };
			a_constants.heightRamps = { lowScale, highScale, lowLow * lowScale, highLow * highScale };

			const auto linear = [](const RE::NiColor& a_color, float a_w) {
				return DirectX::XMFLOAT4{ std::pow(a_color.r, 2.2f), std::pow(a_color.g, 2.2f), std::pow(a_color.b, 2.2f), a_w };
			};
			a_constants.color[0] = linear(a_fog.nearLowColor, a_fog.power);
			a_constants.color[1] = linear(a_fog.nearHighColor, a_fog.clamp);
			a_constants.color[2] = linear(a_fog.farLowColor, a_fog.highDensityScale);
			a_constants.color[3] = linear(a_fog.farHighColor, a_fog.padding);
		}
	}

	void SceneComposite::Create(ID3D11Device* a_device)
	{
		D3D11_BUFFER_DESC bufferDesc{};
		bufferDesc.ByteWidth = sizeof(PassConstants);
		bufferDesc.Usage = D3D11_USAGE_DEFAULT;
		bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		DX::ThrowIfFailed(a_device->CreateBuffer(&bufferDesc, nullptr, _constants.put()));
		_passState = CreateContextState(a_device);
	}

	bool SceneComposite::EnsureTarget()
	{
		auto* sceneColor = engine::GetRenderTargetTexture(kSceneColor);
		if (!sceneColor || !engine::GetRenderTargetSRV(kSceneColor))
			return false;
		if (_texture)
			return true;
		// Same format as the scene color so the result copies straight back.
		auto desc = Describe(sceneColor);
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.SampleDesc = { 1, 0 };
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
		desc.CPUAccessFlags = 0;
		desc.MiscFlags = 0;
		auto* device = Runtime::Get().Device();
		winrt::com_ptr<ID3D11Texture2D> texture;
		DX::ThrowIfFailed(device->CreateTexture2D(&desc, nullptr, texture.put()));
		annotation::SetName(texture.get(), "Raytracing/SceneComposite");
		DX::ThrowIfFailed(device->CreateUnorderedAccessView(texture.get(), nullptr, _uav.put()));
		_texture = std::move(texture);
		return true;
	}

	void SceneComposite::UpdateConstants(ID3D11DeviceContext* a_context)
	{
		const auto& runtime = Runtime::Get();
		PassConstants constants{};
		constants.traceExtent[0] = runtime.Width();
		constants.traceExtent[1] = runtime.Height();

		auto* state = cs::engine::GetGraphicsState();
		const auto camera = state ? cs::engine::GetCapturedWorldCameraRecord(state->frameCount) : std::nullopt;
		if (!camera) {
			a_context->UpdateSubresource(_constants.get(), 0, nullptr, &constants, 0, 0);
			return;
		}

		constants.fogEnabled = 1;
		// CERT's depth is the unjittered clip depth of the camera-relative position.
		DirectX::XMStoreFloat4x4(&constants.clipToCameraRelative,
			DirectX::XMMatrixInverse(nullptr, DirectX::XMLoadFloat4x4(&camera->ViewProjectionUnjittered)));
		constants.cameraRelative = { camera->ViewToWorld[0].w, camera->ViewToWorld[1].w, camera->ViewToWorld[2].w, camera->PosAdjust.z };
		PackFog(state->fogState, constants);

		// The composite's glare is view space; world space gives the same dot product.
		float sunX = 0.0f, sunY = 0.0f, sunZ = 0.0f;
		if (const auto glare = cs::engine::GetSunGlare(); glare.intensity > 0.0f && cs::engine::TryGetSunDirectionWS(sunX, sunY, sunZ)) {
			constants.sunDirection = { -sunX, -sunY, -sunZ, glare.intensity };
			constants.sunColor = { glare.color.x, glare.color.y, glare.color.z, kSunGlarePower };
		} else {
			constants.sunColor.w = kSunGlarePower;
		}
		a_context->UpdateSubresource(_constants.get(), 0, nullptr, &constants, 0, 0);
	}

	void SceneComposite::Run(ID3D11DeviceContext* a_context, ID3D11ComputeShader* a_shader, ID3D11ShaderResourceView* a_traced, ID3D11ShaderResourceView* a_depth)
	{
		auto* sceneTexture = engine::GetRenderTargetTexture(kSceneColor);
		auto* sceneSRV = engine::GetRenderTargetSRV(kSceneColor);
		if (!sceneTexture || !sceneSRV)
			throw std::runtime_error("scene color unavailable at the post-sky composite");
		const auto scene = Describe(sceneTexture);
		const auto composite = Describe(_texture.get());
		if (scene.Width != composite.Width || scene.Height != composite.Height || scene.Format != composite.Format)
			throw std::runtime_error(std::format("the scene color target changed to {}x{}; restart the game to resume", scene.Width, scene.Height));

		annotation::ScopedEvent event("Raytracing::SceneComposite");
		{
			ScopedContextState scope(a_context, _passState.get());
			ID3D11ShaderResourceView* srvs[] = { a_traced, sceneSRV, a_depth };
			auto* uav = _uav.get();
			auto* buffer = _constants.get();
			a_context->CSSetShader(a_shader, nullptr, 0);
			a_context->CSSetShaderResources(0, static_cast<UINT>(std::size(srvs)), srvs);
			a_context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
			a_context->CSSetConstantBuffers(0, 1, &buffer);
			a_context->Dispatch(Groups(composite.Width), Groups(composite.Height), 1);
		}
		engine::CopyResourcePreservingOM(a_context, sceneTexture, _texture.get());
	}
}
