#include "RainLayers.h"

#include "PCH.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameState.h"
#include "Render/Occlusion/PrecipitationOcclusion.h"
#include "Render/RenderExtents.h"
#include "Render/SharedData.h"
#include "Render/SkyReflectionCube.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

#include "RE/B/BSParticleShaderCubeEmitter.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>

namespace cs::features
{
	namespace
	{
		constexpr std::uint32_t kReleaseIdleFrames = 600;
		constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

		// These mirror Layers.hlsl, Curtains.hlsl and DropLight.hlsli.
		constexpr UINT kSkyTableWidth = 64;
		constexpr UINT kSkyTableHeight = 32;
		constexpr UINT kReducedScale = 4;  // shell fields and curtains
		constexpr UINT kShellSegments = 64;

		constexpr UINT kDropConstantsSlot = 2;
		constexpr UINT kSkyTableSlot = 7;
		constexpr UINT kOcclusionMapSlot = 2;
		constexpr UINT kSceneDepthSlot = 4;
		constexpr UINT kSamplerCount = 5;

		// The rain draw's geometry buffer; the shaders name the rows they read.
		struct alignas(16) DropConstants
		{
			float colorScale = 1.0f;
			DirectX::XMFLOAT4A occlusionMapSize{};
			DirectX::XMFLOAT4 pad0[2]{};
			DirectX::XMFLOAT4X4 worldView{};
			DirectX::XMFLOAT4X4 occlusion{};
			DirectX::XMFLOAT4 pad1[2]{};
			DirectX::XMFLOAT4 rainVolumeSize{};
		};
		static_assert(offsetof(DropConstants, occlusionMapSize) == 16);
		static_assert(offsetof(DropConstants, worldView) == 64);
		static_assert(offsetof(DropConstants, occlusion) == 128);
		static_assert(offsetof(DropConstants, rainVolumeSize) == 224);

		void SetTargets(ID3D11DeviceContext* a_context, std::span<ID3D11RenderTargetView* const> a_targets,
			ID3D11DepthStencilView* a_depth, UINT a_width, UINT a_height)
		{
			a_context->OMSetRenderTargets(static_cast<UINT>(a_targets.size()), a_targets.data(), a_depth);
			const D3D11_VIEWPORT viewport{ 0.0f, 0.0f, static_cast<float>(a_width), static_cast<float>(a_height), 0.0f, 1.0f };
			a_context->RSSetViewports(1, &viewport);
		}

		constexpr UINT ReducedSize(UINT a_full) { return (a_full + kReducedScale - 1) / kReducedScale; }

		// The rendered part, and the texel past it that upsampling reads.
		constexpr UINT ReducedView(UINT a_render, UINT a_full)
		{
			return std::min(ReducedSize(a_render) + 1, ReducedSize(a_full));
		}
	}

	struct RainLayers::SceneTargets
	{
		ID3D11RenderTargetView* color = nullptr;
		ID3D11ShaderResourceView* depth = nullptr;
		ID3D11DepthStencilView* depthTest = nullptr;
		render::Extent full;
		render::Extent render;

		[[nodiscard]] UINT ReducedWidth() const noexcept { return ReducedView(render.width, full.width); }
		[[nodiscard]] UINT ReducedHeight() const noexcept { return ReducedView(render.height, full.height); }
	};

	RainLayers::SceneTargets RainLayers::GetSceneTargets()
	{
		const auto* depth = engine::ResolveDepthStencilTarget(RE::BSGraphics::DepthStencilTargetID::kMain);
		const auto resolution = render::GetRenderResolution();
		return {
			.color = engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kMain),
			.depth = engine::GetSceneDepthSRV(),
			.depthTest = depth ? reinterpret_cast<ID3D11DepthStencilView*>(depth->dsViewReadOnlyDepthStencil[0]) : nullptr,
			.full = resolution.output,
			.render = resolution.render
		};
	}

	void RainLayers::Create(ID3D11Device* a_device, ID3D11BlendState* a_alphaBlend)
	{
		_pass.Create(a_device);
		_alphaBlend.copy_from(a_alphaBlend);
		const D3D11_DEPTH_STENCIL_DESC depth{
			.DepthEnable = TRUE,
			.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO,
			.DepthFunc = D3D11_COMPARISON_LESS_EQUAL
		};
		DX::ThrowIfFailed(a_device->CreateDepthStencilState(&depth, _depthTest.put()));
		render::annotation::SetName(_depthTest.get(), "RealRain/Layers.DepthTest");
		_constants = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<DropConstants>());
		_constants->SetName("RealRain/Layers.Constants");
	}

	RainLayers::CompiledShader RainLayers::Compile(Shader a_shader)
	{
		constexpr auto kLayers = L"Data\\Shaders\\RealRain\\Layers.hlsl";
		constexpr auto kCurtains = L"Data\\Shaders\\RealRain\\Curtains.hlsl";
		switch (a_shader) {
		case Shader::kSkyTable:
			return { a_shader, util::CompilePixelShader("RealRain/DropSkyTable.PS", L"Data\\Shaders\\RealRain\\DropSkyLight.hlsl", { { "RAIN_SKY_CUBE_REGISTER", "t0" } }) };
		case Shader::kShellFields:
			return { a_shader, util::CompilePixelShader("RealRain/ShellFields.PS", kLayers, { { "SHELL_FIELDS", "" } }) };
		case Shader::kShellsVS:
			return { a_shader, util::CompileVertexShader("RealRain/Layers.VS", kLayers) };
		case Shader::kShellsPS:
			return { a_shader, util::CompilePixelShader("RealRain/Layers.PS", kLayers) };
		case Shader::kCurtainsTrace:
			return { a_shader, util::CompilePixelShader("RealRain/CurtainsTrace.PS", kCurtains, { { "CURTAINS_TRACE", "" } }) };
		case Shader::kCurtainsComposite:
			return { a_shader, util::CompilePixelShader("RealRain/CurtainsComposite.PS", kCurtains, { { "CURTAINS_COMPOSITE", "" } }) };
		default:
			return { a_shader, nullptr };
		}
	}

	bool RainLayers::PrepareShaders(std::span<const Shader> a_shaders)
	{
		// Off the startup batch: these compile for long, and rain can wait.
		if (!_compiler.IsRunning())
			_compiler.Start([] { return &RainLayers::Compile; });
		for (auto& result : _compiler.TakeResults()) {
			const auto index = static_cast<std::size_t>(result.id);
			_shaderStates[index] = result.object ? ShaderState::kReady : ShaderState::kFailed;
			_shaders[index] = std::move(result.object);
		}
		bool ready = true;
		for (const auto shader : a_shaders) {
			auto& state = _shaderStates[static_cast<std::size_t>(shader)];
			if (state == ShaderState::kIdle) {
				state = ShaderState::kCompiling;
				_compiler.Push(shader);
			}
			ready &= state == ShaderState::kReady;
		}
		return ready;
	}

	void RainLayers::EnsureShellResources(ID3D11Device* a_device, std::uint32_t a_width, std::uint32_t a_height)
	{
		if (!_driftTable) {
			auto table = std::make_unique<buffer::StructuredBuffer>(
				buffer::StructuredBufferDesc<DirectX::XMFLOAT4>(RainModel::MotionHistory::kTableSize, false, true), RainModel::MotionHistory::kTableSize);
			table->CreateSRV();
			table->SetName("RealRain/DriftTable");
			_driftTable = std::move(table);
		}
		if (_fields && _fields->desc.Width == a_width && _fields->desc.Height == a_height)
			return;
		const D3D11_TEXTURE2D_DESC desc{
			.Width = a_width,
			.Height = a_height,
			.MipLevels = 1,
			.ArraySize = kFieldSlices,
			.Format = kFormat,
			.SampleDesc = { .Count = 1 },
			.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE
		};
		_fields.reset();
		auto fields = std::make_unique<buffer::Texture2D>(desc);
		fields->CreateSRV();
		fields->SetName("RealRain/ShellFields.Texture", "RealRain/ShellFields.SRV");
		for (UINT slice = 0; slice < kFieldSlices; ++slice) {
			const CD3D11_RENDER_TARGET_VIEW_DESC view(D3D11_RTV_DIMENSION_TEXTURE2DARRAY, kFormat, 0, slice, 1);
			_fieldTargets[slice] = nullptr;
			DX::ThrowIfFailed(a_device->CreateRenderTargetView(fields->resource.get(), &view, _fieldTargets[slice].put()));
			render::annotation::SetName(_fieldTargets[slice].get(), "RealRain/ShellFields.RTV");
		}
		_fields = std::move(fields);
	}

	void RainLayers::EnsureCurtainResources(std::uint32_t a_width, std::uint32_t a_height)
	{
		if (_curtains[1] && _curtains[1]->desc.Width == a_width && _curtains[1]->desc.Height == a_height)
			return;
		_curtainFrame = 0;
		for (auto& texture : _curtains) {
			texture.reset();
			texture = buffer::CreateRenderSizeTexture(a_width, a_height, kFormat,
				D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, "RealRain/Curtains");
		}
	}

	void RainLayers::Draw(ID3D11DeviceContext* a_context, const Frame& a_frame)
	{
		const bool shells = a_frame.shells && PrepareShaders(kShellShaders);
		const bool curtains = a_frame.curtains && PrepareShaders(kCurtainShaders);
		if ((!shells && !curtains) || !_constants)
			return;
		const auto scene = GetSceneTargets();
		const auto camera = engine::GetCapturedWorldCameraRecord();
		auto* device = engine::GetDevice();
		if (!scene.color || !scene.depth || !scene.depthTest || !camera || !device)
			return;

		_idleFrames = 0;
		if (!_skyTable)
			_skyTable = buffer::CreateRenderSizeTexture(kSkyTableWidth, kSkyTableHeight, kFormat,
				D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, "RealRain/DropSkyTable");
		const UINT width = ReducedSize(scene.full.width);
		const UINT height = ReducedSize(scene.full.height);
		if (curtains)
			EnsureCurtainResources(width, height);
		if (shells) {
			EnsureShellResources(device, width, height);
			a_frame.history.FillDriftTable(a_frame.dropMotion, _driftUpload);
			_driftTable->Update(_driftUpload.data(), sizeof(_driftUpload));
		}

		DropConstants constants{
			.occlusionMapSize = DirectX::XMFLOAT4A{ static_cast<float>(engine::kOcclusionMapSize), 1.0f / static_cast<float>(scene.full.width), 1.0f / static_cast<float>(scene.full.height), 0.0f },
			.rainVolumeSize = { a_frame.emitter.boxSize, 0.0f, 0.0f, 0.0f }
		};
		// FO4: the engine's map is camera-relative, so the model matrix is the view.
		DirectX::XMStoreFloat4x4(&constants.worldView, DirectX::XMMatrixTranspose(DirectX::XMLoadFloat4x4(&camera->View)));
		static_assert(sizeof(constants.occlusion) == sizeof(a_frame.emitter.occlusionMatrix));
		std::memcpy(&constants.occlusion, a_frame.emitter.occlusionMatrix, sizeof(constants.occlusion));
		_constants->Update(constants);

		const render::FullscreenPass::Scope pass(_pass, a_context, _skyTable->rtv.get(), kSkyTableWidth, kSkyTableHeight);
		if (!pass.IsActive())
			return;
		// FO4: the scene test and the scene read both use the raw main depth.
		render::BindNativeDepthSharedData(a_context);
		auto* constantBuffer = _constants->CB();
		a_context->VSSetConstantBuffers(kDropConstantsSlot, 1, &constantBuffer);
		a_context->PSSetConstantBuffers(kDropConstantsSlot, 1, &constantBuffer);
		std::array<ID3D11SamplerState*, kSamplerCount> samplers;
		samplers.fill(render::GetLinearClampSampler());
		a_context->PSSetSamplers(0, kSamplerCount, samplers.data());
		{
			const render::annotation::ScopedEvent event("RealRain::DropSkyTable");
			auto* sky = engine::GetSkyReflectionCubeSRV();
			a_context->PSSetShaderResources(0, 1, &sky);
			pass.Draw(Get<ID3D11PixelShader>(Shader::kSkyTable));
		}
		// Curtains first: they hang behind the shells.
		if (curtains)
			DrawCurtains(a_context, pass, scene);
		if (shells)
			DrawShells(a_context, pass, scene, a_frame);
		// The swapped state would keep the engine's views alive.
		a_context->ClearState();
	}

	void RainLayers::DrawCurtains(ID3D11DeviceContext* a_context, const render::FullscreenPass::Scope& a_pass, const SceneTargets& a_scene)
	{
		const render::annotation::ScopedEvent event("RealRain::Curtains");
		const auto& history = *_curtains[_currentCurtains];
		_currentCurtains ^= 1u;
		const auto& traced = *_curtains[_currentCurtains];
		// An older trace would be reprojected with the wrong camera.
		const auto frame = render::GetFrameState().engineFrame;
		if (std::exchange(_curtainFrame, frame) + 1 != frame) {
			constexpr std::array<float, 4> kNone{};
			a_context->ClearRenderTargetView(history.rtv.get(), kNone.data());
		}

		auto* target = traced.rtv.get();
		SetTargets(a_context, std::span{ &target, 1 }, nullptr, a_scene.ReducedWidth(), a_scene.ReducedHeight());
		ID3D11ShaderResourceView* resources[]{ a_scene.depth, history.srv.get() };
		a_context->PSSetShaderResources(kSceneDepthSlot, 2, resources);
		a_pass.Draw(Get<ID3D11PixelShader>(Shader::kCurtainsTrace));

		SetTargets(a_context, std::span{ &a_scene.color, 1 }, nullptr, a_scene.render.width, a_scene.render.height);
		resources[1] = traced.srv.get();
		a_context->PSSetShaderResources(kSceneDepthSlot, 2, resources);
		auto* skyTable = _skyTable->srv.get();
		a_context->PSSetShaderResources(kSkyTableSlot, 1, &skyTable);
		a_context->OMSetBlendState(_alphaBlend.get(), nullptr, 0xFFFFFFFFu);
		a_pass.Draw(Get<ID3D11PixelShader>(Shader::kCurtainsComposite));
		a_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
		_curtainDraws.fetch_add(1, std::memory_order_relaxed);
	}

	void RainLayers::DrawShells(ID3D11DeviceContext* a_context, const render::FullscreenPass::Scope& a_pass, const SceneTargets& a_scene, const Frame& a_frame)
	{
		{
			const render::annotation::ScopedEvent event("RealRain::ShellFields");
			std::array<ID3D11RenderTargetView*, kFieldSlices> targets;
			std::ranges::transform(_fieldTargets, targets.begin(), [](const auto& a_view) { return a_view.get(); });
			SetTargets(a_context, targets, nullptr, a_scene.ReducedWidth(), a_scene.ReducedHeight());
			a_context->PSSetShaderResources(kSceneDepthSlot, 1, &a_scene.depth);
			a_pass.Draw(Get<ID3D11PixelShader>(Shader::kShellFields));
		}
		const render::annotation::ScopedEvent event("RealRain::Layers");
		SetTargets(a_context, std::span{ &a_scene.color, 1 }, a_scene.depthTest, a_scene.render.width, a_scene.render.height);
		ID3D11ShaderResourceView* resources[]{
			engine::GetDepthStencilDepthSRV(RE::BSGraphics::DepthStencilTargetID::kRainOcclusion),
			nullptr,  // FO4: no underwater mask; the rain skips frames under water
			a_scene.depth,
			_fields->srv.get(),
			_driftTable->SRV(),
			_skyTable->srv.get(),
			a_frame.zenithDepth
		};
		a_context->PSSetShaderResources(kOcclusionMapSlot, static_cast<UINT>(std::size(resources)), resources);
		a_context->OMSetBlendState(_alphaBlend.get(), nullptr, 0xFFFFFFFFu);
		a_context->OMSetDepthStencilState(_depthTest.get(), 0);
		a_context->VSSetShader(Get<ID3D11VertexShader>(Shader::kShellsVS), nullptr, 0);
		a_context->PSSetShader(Get<ID3D11PixelShader>(Shader::kShellsPS), nullptr, 0);
		a_context->Draw(kShellSegments * 6, 0);
		_shellDraws.fetch_add(1, std::memory_order_relaxed);
	}

	void RainLayers::ReleaseIdle() noexcept
	{
		if (!_skyTable || ++_idleFrames <= kReleaseIdleFrames)
			return;
		_skyTable.reset();
		_fields.reset();
		_fieldTargets = {};
		_driftTable.reset();
		_curtains = {};
	}

	void RainLayers::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		const auto state = [this](std::span<const Shader> a_shaders) {
			constexpr std::array<std::string_view, 4> kNames{ "idle", "compiling", "ready", "failed" };
			auto worst = ShaderState::kReady;
			for (const auto shader : a_shaders) {
				const auto each = _shaderStates[static_cast<std::size_t>(shader)].load(std::memory_order_relaxed);
				if (each == ShaderState::kFailed || (worst != ShaderState::kFailed && each < worst))
					worst = each;
			}
			return kNames[static_cast<std::size_t>(worst)];
		};
		a_sink.Field("shell_shaders", state(kShellShaders))
			.Field("shell_draws", _shellDraws.load(std::memory_order_relaxed))
			.Field("curtain_shaders", state(kCurtainShaders))
			.Field("curtain_draws", _curtainDraws.load(std::memory_order_relaxed));
	}
}
