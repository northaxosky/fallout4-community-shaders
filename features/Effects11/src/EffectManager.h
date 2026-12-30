#pragma once

#include "Effect.h"
#include "Effects11Settings.h"
#include "Render/FullscreenPass.h"

namespace cs::features::effects11
{
	class EffectManager
	{
	public:
		void Create(ID3D11Device* a_device);
		[[nodiscard]] bool Ready() const noexcept { return _fullscreen.Ready(); }

		bool LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error)
		{
			return _effect.LoadFXFile(a_device, a_source, a_error);
		}

		void ReleaseOutput()
		{
			_output = {};
			_corrected = {};
		}

		// FO4 can rewrite the scene between cinematic draws in one frame.
		// Reuse the allocation, never the previous draw's pixels.
		ID3D11ShaderResourceView* ExecuteEffects(ID3D11DeviceContext* a_context, bool a_og, bool a_scaled,
			const Settings& a_settings, std::uint32_t a_frame)
		{
			const auto& technique = _effect.Select(a_settings.UseOriginalPostProcessing);
			if (!a_context || !Ready() || !technique.pass)
				return nullptr;
			auto inputs = technique.ReadInputs(a_context, a_og, a_scaled, _output.texture.get());
			if (!inputs.size.IsValid())
				return nullptr;
			if (_output.size != inputs.size) {
				ReleaseOutput();
				winrt::com_ptr<ID3D11Device> device;
				a_context->GetDevice(device.put());
				if (!_output.Create(device.get(), inputs.size, DXGI_FORMAT_R10G10B10A2_UNORM))
					return nullptr;
			}

			if (technique.textures[0] && !ApplyColorCorrection(a_context, inputs, a_settings, a_frame))
				return nullptr;

			const render::FullscreenPass::Scope scope(_fullscreen, a_context, _output.rtv.get(), inputs.size.width, inputs.size.height);
			if (!scope.IsActive())
				return nullptr;
			// A discarded pixel must never expose the previous frame.
			constexpr float clear[4]{};
			a_context->ClearRenderTargetView(_output.rtv.get(), clear);
			const bool drawn = technique.Draw(a_context, inputs);
			// Drop temporary views before Scope swaps back to the game.
			a_context->ClearState();
			return drawn ? _output.srv.get() : nullptr;
		}

	private:
		bool ApplyColorCorrection(ID3D11DeviceContext* a_context, Inputs& a_inputs, const Settings& a_settings, std::uint32_t a_frame);

		struct Output
		{
			render::Extent size;
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
			winrt::com_ptr<ID3D11RenderTargetView> rtv;
			winrt::com_ptr<ID3D11UnorderedAccessView> uav;

			bool Create(ID3D11Device* a_device, render::Extent a_size, DXGI_FORMAT a_format, bool a_writable = false)
			{
				D3D11_TEXTURE2D_DESC desc{
					a_size.width, a_size.height, 1, 1, a_format, { 1, 0 },
					D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET
				};
				if (a_writable)
					desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
				if (FAILED(a_device->CreateTexture2D(&desc, nullptr, texture.put())) ||
					FAILED(a_device->CreateShaderResourceView(texture.get(), nullptr, srv.put())) ||
					FAILED(a_device->CreateRenderTargetView(texture.get(), nullptr, rtv.put())) ||
					(a_writable && FAILED(a_device->CreateUnorderedAccessView(texture.get(), nullptr, uav.put()))))
					return false;
				size = a_size;
				return true;
			}
		};

		Effect _effect;
		render::FullscreenPass _fullscreen;
		Output _output;
		Output _corrected;
		winrt::com_ptr<ID3D11PixelShader> _correctionPS;
		winrt::com_ptr<ID3D11ComputeShader> _correctionCS;
		winrt::com_ptr<ID3D11Buffer> _params;
	};
}
