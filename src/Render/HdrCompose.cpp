#include "Render/HdrCompose.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/RendererContext.h"
#include "Render/ShaderStage.h"
#include "Render/SharedData.h"
#include "Utils/ShaderCompile.h"

#include <format>

namespace cs::render::hdr
{
	namespace
	{
		auto* L = cs::log::Get("cs.render.hdrcompose");

		// HDROutputCS PerFrame; the unused tail serves the UI and AutoHDR paths.
		struct alignas(16) PerFrame
		{
			float enableHDR, paperWhite, peakNits, skipUIComposite;
			float uiBrightness, isSceneLinear, isMainOrLoadingMenu, fgTweenMenuMidAlphaBoost;
			float previewSDR, applyAutoHDR, windowsHdr, pad0;
		};
		static_assert(sizeof(PerFrame) == 48);

		winrt::com_ptr<ID3D11ComputeShader> CompileCompute(ID3D11Device& a_device, const wchar_t* a_path, const char* a_name)
		{
			// Compiled directly: the shader cache and device are not up at chain creation.
			std::string error;
			const auto blob = util::CompileShaderToBlob(a_path, {}, "cs_5_0", "main", &error);
			if (!blob) {
				L->error("{} failed to compile: {}", a_name, error);
				return nullptr;
			}
			winrt::com_ptr<ID3D11ComputeShader> shader;
			const HRESULT result = a_device.CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put());
			if (FAILED(result)) {
				L->error("{} was rejected by the device: {:#010x}", a_name, static_cast<std::uint32_t>(result));
				return nullptr;
			}
			annotation::SetName(shader.get(), std::format("Render/HdrCompose.{}", a_name));
			return shader;
		}
	}

	bool Compose::Initialize(ID3D11Device& a_device)
	{
		Reset();
		D3D11_BUFFER_DESC desc{};
		desc.ByteWidth = sizeof(PerFrame);
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		_shader = CompileCompute(a_device, L"Data\\Shaders\\HDRDisplay\\HDROutputCS.hlsl", "HDROutputCS");
		_toScRgb = CompileCompute(a_device, L"Data\\Shaders\\HDRDisplay\\PqToScRgbCS.hlsl", "PqToScRgbCS");
		if (!_shader || !_toScRgb || FAILED(a_device.CreateBuffer(&desc, nullptr, _constants.put()))) {
			Reset();
			return false;
		}
		annotation::SetName(_constants.get(), "Render/HdrCompose.Constants");
		return true;
	}

	void Compose::Reset() noexcept
	{
		_shader = nullptr;
		_toScRgb = nullptr;
		_constants = nullptr;
	}

	bool Compose::UpdateConstants(ID3D11DeviceContext& a_context, const OutputSettings& a_settings)
	{
		// The interface is already in the frame, so HDROutputCS skips its UI path.
		const PerFrame constants{
			.enableHDR = a_settings.enabled ? 1.0f : 0.0f,
			.paperWhite = a_settings.FrameWhite(),
			.peakNits = a_settings.peakNits,
			.skipUIComposite = 1.0f,
			.uiBrightness = a_settings.uiBrightness,
			.windowsHdr = a_settings.windowsHdr ? 1.0f : 0.0f
		};
		return SUCCEEDED(engine::WriteDiscard(&a_context, _constants.get(), constants));
	}

	void Compose::Run(ID3D11DeviceContext& a_context, ID3D11ComputeShader& a_shader,
		std::span<ID3D11ShaderResourceView* const> a_inputs, ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height)
	{
		// The inputs may still be bound as the engine's targets.
		engine::ComputeOMScope scope(&a_context);
		auto* constants = _constants.get();
		auto* output = &a_output;
		a_context.CSSetConstantBuffers(0, 1, &constants);
		if (!a_inputs.empty())
			a_context.CSSetShaderResources(0, static_cast<UINT>(a_inputs.size()), a_inputs.data());
		a_context.CSSetUnorderedAccessViews(0, 1, &output, nullptr);
		a_context.CSSetShader(&a_shader, nullptr, 0);
		BindSharedData(&a_context, engine::ShaderStage::kCompute);
		a_context.Dispatch((a_width + 7) / 8, (a_height + 7) / 8, 1);
	}

	void Compose::Dispatch(ID3D11DeviceContext& a_context, ID3D11ShaderResourceView& a_frame,
		ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height, const OutputSettings& a_settings)
	{
		if (!UpdateConstants(a_context, a_settings))
			return;
		annotation::ScopedEvent annotationScope("Render::HdrCompose", false);
		ID3D11ShaderResourceView* inputs[]{ &a_frame, &a_frame };
		Run(a_context, *_shader, inputs, a_output, a_width, a_height);
	}

	void Compose::ConvertToScRgb(ID3D11DeviceContext& a_context, ID3D11ShaderResourceView& a_signal,
		ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height, const OutputSettings& a_settings)
	{
		if (!UpdateConstants(a_context, a_settings))
			return;
		annotation::ScopedEvent annotationScope("Render::HdrCompose::ToScRgb", false);
		ID3D11ShaderResourceView* inputs[]{ &a_signal };
		Run(a_context, *_toScRgb, inputs, a_output, a_width, a_height);
	}
}
