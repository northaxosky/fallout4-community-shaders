#include "EffectManager.h"

#include "Render/RendererContext.h"
#include "Utils/CSBuffer.h"
#include "Utils/CSUtil.h"

namespace cs::features::effects11
{
	namespace
	{
		struct ColorCorrectionParams
		{
			float brightness;
			float gammaCurve;
			std::uint32_t frameCount;
			std::uint32_t skipDither;
		};
	}

	void EffectManager::Create(ID3D11Device* a_device)
	{
		_fullscreen.Create(a_device);
		_correctionPS = util::CompilePixelShader("Effects11/ColorCorrectionPS", L"Data\\Shaders\\FO4\\Effects11\\ColorCorrection.ps.hlsl");
		// A writable FP16 texture alone does not guarantee typed reads.
		D3D11_FEATURE_DATA_FORMAT_SUPPORT2 support{ DXGI_FORMAT_R16G16B16A16_FLOAT, 0 };
		constexpr UINT required = D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD | D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE;
		if (SUCCEEDED(a_device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, &support, sizeof(support))) &&
			(support.OutFormatSupport2 & required) == required)
			_correctionCS = util::CompileComputeShader("Effects11/ColorCorrectionCS", L"Data\\Shaders\\FO4\\Effects11\\ColorCorrection.cs.hlsl");

		const auto desc = buffer::ConstantBufferDesc<ColorCorrectionParams>();
		DX::ThrowIfFailed(a_device->CreateBuffer(&desc, nullptr, _params.put()));
		render::annotation::SetName(_params.get(), "Effects11/ColorCorrection");
	}

	bool EffectManager::ApplyColorCorrection(ID3D11DeviceContext* a_context, Inputs& a_inputs, const Settings& a_settings, std::uint32_t a_frame)
	{
		auto& scene = a_inputs.views[0];
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		scene->GetDesc(&view);
		// FO4's unsigned scene has no negative values. Dither here would add visible noise in the dark.
		const bool unsignedScene = view.Format == DXGI_FORMAT_R11G11B10_FLOAT;
		if (unsignedScene && a_settings.Brightness == 1.0f && a_settings.GammaCurve == 1.0f) {
			_corrected = {};
			return true;
		}

		constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		if (_corrected.size != a_inputs.size) {
			winrt::com_ptr<ID3D11Device> device;
			a_context->GetDevice(device.put());
			_corrected = {};
			if (!_corrected.Create(device.get(), a_inputs.size, format, _correctionCS != nullptr)) {
				_corrected = {};
				if (!_correctionCS || !_correctionPS || !_corrected.Create(device.get(), a_inputs.size, format))
					return false;
			}
		}

		const bool compute = view.Format == format && _corrected.uav;
		if (!compute && !_correctionPS)
			return false;
		const ColorCorrectionParams params{ a_settings.Brightness, a_settings.GammaCurve, a_frame, unsignedScene ? 1u : 0u };
		if (FAILED(engine::WriteDiscard(a_context, _params.get(), params)))
			return false;

		const auto [width, height] = a_inputs.size;
		const render::FullscreenPass::Scope scope(_fullscreen, a_context, _corrected.rtv.get(), width, height);
		if (!scope.IsActive())
			return false;
		auto* constants = _params.get();
		if (compute) {
			// Never write through the game's scene view. Work on an FP16 copy.
			winrt::com_ptr<ID3D11Resource> source;
			scene->GetResource(source.put());
			a_context->OMSetRenderTargets(0, nullptr, nullptr);
			a_context->CopySubresourceRegion(_corrected.texture.get(), 0, 0, 0, 0, source.get(), 0, nullptr);
			auto* uav = _corrected.uav.get();
			a_context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
			a_context->CSSetConstantBuffers(0, 1, &constants);
			a_context->CSSetShader(_correctionCS.get(), nullptr, 0);
			a_context->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
		} else {
			auto* input = scene.get();
			a_context->PSSetShaderResources(0, 1, &input);
			a_context->PSSetConstantBuffers(0, 1, &constants);
			scope.Draw(_correctionPS.get());
		}
		a_context->ClearState();
		scene = _corrected.srv;
		return true;
	}
}
