#include "Camera.h"

#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameGenerationOrchestration.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Render/TemporalPipeline.h"
#include "Render/TemporalRenderer.h"
#include "Utils/CSUtil.h"
#include "Utils/ShaderCompile.h"

#include <algorithm>

#include <cmath>
#include <stdexcept>

namespace cs::features::post_processing
{
	CameraOptics Camera::ReadOptics(const Settings& s) noexcept
	{
		if (!s.FollowGameCamera)
			return s.ResolveOptics(0);
		const auto camera = engine::GetCapturedWorldCameraRecord(render::GetFrameState().engineFrame);
		const auto size = render::GetRenderResolution().output;
		const float aspect = size.IsValid() ? float(size.width) / size.height : 1.f;
		return s.ResolveOptics(camera ? camera->ProjectionUnjittered._11 : 0.0f, aspect);
	}

	Camera::Camera(ID3D11Device* a_device, ID3D11PixelShader* a_tonemap)
	{
		_tonemap.copy_from(a_tonemap);
		DX::ThrowIfFailed(a_device->CreateDeferredContext(0, _commands.put()));
		std::string error;
		const auto vs = util::CompileShaderToBlob(L"Data\\Shaders\\PostProcessing\\fullscreen.hlsli", {}, "vs_5_0", "FullscreenTriangleVS", &error);
		if (!vs)
			throw std::runtime_error("Camera vertex shader compilation failed. " + error);
		DX::ThrowIfFailed(a_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, _vertex.put()));
		const auto pixel = [&](const wchar_t* path, const char* name) {
			const auto ps = util::CompileShaderToBlob(path, {}, "ps_5_0", "main", &error);
			if (!ps)
				throw std::runtime_error(std::format("{} compilation failed. {}", name, error));
			winrt::com_ptr<ID3D11PixelShader> shader;
			DX::ThrowIfFailed(a_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, shader.put()));
			render::annotation::SetName(shader.get(), name);
			return shader;
		};
		_lens = pixel(L"Data\\Shaders\\PostProcessing\\Camera\\camera.ps.hlsl", "PostProcessing/Camera");
		_finish = pixel(L"Data\\Shaders\\PostProcessing\\Camera\\camera_finish.ps.hlsl", "PostProcessing/Finish");
		_constants.Create("PostProcessing/Camera");
		_optics.Create("PostProcessing/Optics");
		_clearMotion = util::CompileComputeShader("PostProcessing/BorderMotion", L"Data\\Shaders\\FO4\\PostProcessing\\BorderMotion.cs.hlsl");
		if (_clearMotion)
			_border.Create("PostProcessing/BorderMotion");
	}

	void Camera::Bypass(ID3D11DeviceContext* a_context) noexcept
	{
		ID3D11ShaderResourceView* views[2]{};
		ID3D11Buffer* empty = nullptr;
		engine::BindInjectionShaderResources(a_context, render::kOpticsSlot, 2, views);
		engine::BindInjectionConstantBuffers(a_context, render::kOpticsConstantsSlot, 1, &empty);
	}

	void Camera::Bind(ID3D11DeviceContext* a_context, const Settings& s)
	{
		const auto res = render::GetRenderResolution();
		if ((!s.camera && !s.border) || !res.output.IsValid()) {
			Bypass(a_context);
			return;
		}

		auto* depth = s.border && s.DepthThreshold > 0 ? render::GetCinematicDepth(a_context) : nullptr;
		auto* output = s.camera ? Draw(a_context, s, res.output.width, res.output.height) : nullptr;
		Optics data{
			.color = { s.BorderColor[0], s.BorderColor[1], s.BorderColor[2], s.DepthThreshold },
			.width = res.output.width,
			.height = res.output.height,
			.camera = output ? 1u : 0u
		};
		if (s.border && (s.DepthThreshold == 0 || depth))
			data.border = s.Scale;
		auto* cb = _optics.Update(data);
		if (_clearMotion && cb && std::ranges::any_of(data.border, [](float width) { return width > 0; }))
			ClearBorderMotion(a_context, cb, depth);
		ID3D11ShaderResourceView* views[]{ output, depth };
		engine::BindInjectionShaderResources(a_context, render::kOpticsSlot, 2, views);
		engine::BindInjectionConstantBuffers(a_context, render::kOpticsConstantsSlot, 1, &cb);
	}

	void Camera::ClearBorderMotion(ID3D11DeviceContext* a_context, ID3D11Buffer* a_optics, ID3D11ShaderResourceView* a_depth)
	{
		const auto* renderer = render::TemporalRenderer::GetSingleton();
		if (!renderer || !renderer->HasPendingFrameGenerationInputs())
			return;

		// The presenter owns this copy. Never modify the engine motion target or its history.
		auto& pipeline = render::TemporalPipeline::Get();
		const auto capture = pipeline.GetFrameGenerationCaptureResources();
		const auto [width, height] = renderer->GetRenderSize();
		if (!capture.ready || !capture.motion.uav || !width || !height ||
			width > capture.width || height > capture.height)
			return;

		// ISHDR bypasses the border for Pip-Boy pixels, even at a zero depth threshold.
		winrt::com_ptr<ID3D11ShaderResourceView> mask;
		winrt::com_ptr<ID3D11SamplerState> sampler;
		a_context->PSGetShaderResources(3, 1, mask.put());
		a_context->PSGetSamplers(3, 1, sampler.put());
		// Forward empty slots too. A missing mask exempts no pixels in ISHDR.

		const auto w = static_cast<float>(width);
		const auto h = static_cast<float>(height);
		auto* cb = _border.Update({ w, h, 1.f / w, 1.f / h });
		if (!cb || !pipeline.AcquireFrameGenerationInputWrite())
			return;

		const render::annotation::ScopedEvent event{ "PostProcessing::BorderMotion" };
		auto* ctx = _commands.get();
		ctx->CSSetShader(_clearMotion.get(), nullptr, 0);
		ctx->CSSetConstantBuffers(1, 1, &cb);
		ctx->CSSetConstantBuffers(render::kOpticsConstantsSlot, 1, &a_optics);
		ctx->CSSetShaderResources(render::kOpticsSlot.first + 1, 1, &a_depth);
		auto* maskView = mask.get();
		auto* maskSampler = sampler.get();
		ctx->CSSetShaderResources(3, 1, &maskView);
		ctx->CSSetSamplers(3, 1, &maskSampler);
		ctx->CSSetUnorderedAccessViews(0, 1, &capture.motion.uav, nullptr);
		ctx->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
		winrt::com_ptr<ID3D11CommandList> commands;
		DX::ThrowIfFailed(ctx->FinishCommandList(FALSE, commands.put()));
		a_context->ExecuteCommandList(commands.get(), TRUE);
	}

	ID3D11ShaderResourceView* Camera::Draw(ID3D11DeviceContext* a_context, const Settings& s, UINT a_width, UINT a_height)
	{
		const render::annotation::ScopedEvent event{ "PostProcessing::Camera" };
		if (!_color || _color->desc.Width != a_width || _color->desc.Height != a_height) {
			const auto make = [&](std::string_view name) {
				return buffer::CreateRenderSizeTexture(a_width, a_height, DXGI_FORMAT_R16G16B16A16_FLOAT,
					D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, name);
			};
			_distorted = make("PostProcessing/Lens");
			_color = make("PostProcessing/Camera");
		}
		const float width = static_cast<float>(a_width);
		const float height = static_cast<float>(a_height);
		const float aspect = width / height;
		auto* cameraCB = _constants.Update({ .screen = { width, height, 1 / width, 1 / height },
			.lens = { s.LensDistortion, aspect, 0.5f * std::sqrt(aspect * aspect + 1), ReadOptics(s).horizontalFov },
			.aberration = { s.ChromaticAberration[0], s.ChromaticAberration[1], s.ChromaticAberration[2], s.AberrationFalloff },
			.softness = { s.BlurRadius, s.BlurStrength, s.BlurFalloff, 0 },
			.noise = { s.GrainSize, s.GrainColor, s.GrainIntensity, 0 } });

		// FO4 still needs the cinematic target for refraction. Grade off-screen without fade or border,
		// then let the engine draw restore Pip-Boy pixels and apply its fade once.
		auto* ctx = _commands.get();
		ID3D11Buffer* buffers[11]{};
		a_context->PSGetConstantBuffers(1, 11, buffers);
		ctx->PSSetConstantBuffers(1, 11, buffers);
		for (auto* buffer : buffers)
			if (buffer)
				buffer->Release();
		// Copy the wave parameters without feeding the camera's own optics back into this draw.
		winrt::com_ptr<ID3D11Buffer> wave;
		a_context->PSGetConstantBuffers(render::kDiffractionConstantsSlot, 1, wave.put());
		auto* parameters = wave.get();
		ctx->PSSetConstantBuffers(render::kDiffractionConstantsSlot, 1, &parameters);
		ID3D11SamplerState* samplers[4]{};
		a_context->PSGetSamplers(0, 4, samplers);
		ctx->PSSetSamplers(0, 4, samplers);
		for (auto* sampler : samplers)
			if (sampler)
				sampler->Release();
		const auto copy = [&](UINT first, UINT count) {
			ID3D11ShaderResourceView* inputs[5]{};
			a_context->PSGetShaderResources(first, count, inputs);
			ctx->PSSetShaderResources(first, count, inputs);
			for (auto* input : inputs)
				if (input)
					input->Release();
		};
		copy(0, 4);
		copy(render::kGradingLutSlot, 3);
		copy(render::kExternalLutSlot, 2);
		// Per-pixel grading samples the eight volumes before the camera pass.
		if (s.skipLUT) {
			copy(render::kDisplayLutSlot, render::kDisplayLutSlot.count);
			copy(render::kFinishingLutSlot, render::kFinishingLutSlot.count);
		}
		copy(render::kPostSceneSlot, render::kPostSceneSlot.count);
		copy(render::kGhostSlot, render::kGhostSlot.count);
		copy(render::kDiffractionSlot, render::kDiffractionSlot.count);
		copy(render::kLocalExposureSlot, 3);

		const D3D11_VIEWPORT viewport{ 0, 0, width, height, 0, 1 };
		ctx->RSSetViewports(1, &viewport);
		ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		ctx->VSSetShader(_vertex.get(), nullptr, 0);
		const auto draw = [&](ID3D11PixelShader* shader, ID3D11RenderTargetView* target) {
			ctx->OMSetRenderTargets(1, &target, nullptr);
			ctx->PSSetShader(shader, nullptr, 0);
			ctx->Draw(3, 0);
			ctx->OMSetRenderTargets(0, nullptr, nullptr);
		};
		for (const auto slot : { render::kLensSamplerSlot.first, render::kBloomSamplerSlot.first }) {
			winrt::com_ptr<ID3D11SamplerState> state;
			a_context->PSGetSamplers(slot, 1, state.put());
			auto* value = state.get();
			ctx->PSSetSamplers(slot, 1, &value);
		}
		auto* sampler = render::GetLinearClampSampler();
		ctx->PSSetSamplers(render::kLinearClampSamplerSlot.first, 1, &sampler);
		draw(_tonemap.get(), _color->rtv.get());
		ctx->PSSetSamplers(0, 1, &sampler);
		ctx->PSSetConstantBuffers(1, 1, &cameraCB);
		auto* input = _color->srv.get();
		ctx->PSSetShaderResources(0, 1, &input);
		draw(_lens.get(), _distorted->rtv.get());
		input = _distorted->srv.get();
		ctx->PSSetShaderResources(0, 1, &input);
		draw(_finish.get(), _color->rtv.get());
		winrt::com_ptr<ID3D11CommandList> commands;
		DX::ThrowIfFailed(ctx->FinishCommandList(FALSE, commands.put()));
		a_context->ExecuteCommandList(commands.get(), TRUE);
		return _color->srv.get();
	}
}
