#pragma once

#include "Effect.h"
#include "Render/FullscreenPass.h"

namespace cs::features::effects11
{
	class EffectManager
	{
	public:
		void Create(ID3D11Device* a_device) { _fullscreen.Create(a_device); }
		[[nodiscard]] bool Ready() const noexcept { return _fullscreen.Ready(); }

		bool LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error)
		{
			return _effect.LoadFXFile(a_device, a_source, a_error);
		}

		void ReleaseOutput() { _output = {}; }

		// FO4 can rewrite the scene between cinematic draws in one frame.
		// Reuse the allocation, never the previous draw's pixels.
		ID3D11ShaderResourceView* ExecuteEffects(ID3D11DeviceContext* a_context, bool a_og, bool a_scaled)
		{
			if (!a_context || !Ready() || !_effect.Ready())
				return nullptr;
			auto inputs = _effect.ReadInputs(a_context, a_og, a_scaled, _output.texture.get());
			if (!inputs.size.IsValid())
				return nullptr;
			if (_output.size != inputs.size) {
				ReleaseOutput();
				winrt::com_ptr<ID3D11Device> device;
				a_context->GetDevice(device.put());
				if (!_output.Create(device.get(), inputs.size))
					return nullptr;
			}

			const render::FullscreenPass::Scope scope(_fullscreen, a_context, _output.rtv.get(), inputs.size.width, inputs.size.height);
			if (!scope.IsActive())
				return nullptr;
			// A discarded pixel must never expose the previous frame.
			constexpr float clear[4]{};
			a_context->ClearRenderTargetView(_output.rtv.get(), clear);
			const bool drawn = _effect.Draw(a_context, inputs);
			// Drop temporary views before Scope swaps back to the game.
			a_context->ClearState();
			return drawn ? _output.srv.get() : nullptr;
		}

	private:
		struct Output
		{
			render::Extent size;
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
			winrt::com_ptr<ID3D11RenderTargetView> rtv;

			bool Create(ID3D11Device* a_device, render::Extent a_size)
			{
				const D3D11_TEXTURE2D_DESC desc{
					a_size.width, a_size.height, 1, 1, DXGI_FORMAT_R10G10B10A2_UNORM, { 1, 0 },
					D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET
				};
				if (FAILED(a_device->CreateTexture2D(&desc, nullptr, texture.put())) ||
					FAILED(a_device->CreateShaderResourceView(texture.get(), nullptr, srv.put())) ||
					FAILED(a_device->CreateRenderTargetView(texture.get(), nullptr, rtv.put())))
					return false;
				size = a_size;
				return true;
			}
		};

		Effect _effect;
		render::FullscreenPass _fullscreen;
		Output _output;
	};
}
