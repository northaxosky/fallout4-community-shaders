#pragma once

#include "Effect.h"
#include "Effects11Settings.h"
#include "Render/CanonicalDepth.h"
#include "Render/FullscreenPass.h"

namespace cs::features::effects11
{
	class EffectManager
	{
	public:
		void Create(ID3D11Device* a_device);
		[[nodiscard]] bool Ready() const noexcept { return _fullscreen.Ready(); }

		bool LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error,
			std::span<const std::uint8_t> a_post = {})
		{
			Effect effect, post;
			if (!effect.LoadFXFile(a_device, a_source, a_error))
				return false;
			if (!a_post.empty() && !post.LoadFXFile(a_device, a_post, a_error, Effect::Stage::kPost)) {
				a_error = "Effects11PostPass.fx: " + a_error;
				return false;
			}
			// A bad edit must never mix the previous pass with a new tone curve.
			_effect = std::move(effect);
			_post = std::move(post);
			return true;
		}

		void ReleaseOutput()
		{
			_output = {};
			_postOutput = {};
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
			auto inputs = technique.ReadInputs(a_context, a_og, a_scaled, _output.texture.get(), _postOutput.texture.get());
			if (!inputs.size.IsValid())
				return nullptr;
			if (_output.size != inputs.size) {
				ReleaseOutput();
				winrt::com_ptr<ID3D11Device> device;
				a_context->GetDevice(device.put());
				if (!_output.Create(device.get(), inputs.size, DXGI_FORMAT_R10G10B10A2_UNORM))
					return nullptr;
			}

			const auto& post = _post.Select(false);
			const bool usePost = a_settings.EnablePostPassShader && post.pass;
			if (!usePost) {
				_postOutput = {};
			} else if (!_postOutput.rtv) {
				winrt::com_ptr<ID3D11Device> device;
				a_context->GetDevice(device.put());
				if (!_postOutput.Create(device.get(), inputs.size, DXGI_FORMAT_R10G10B10A2_UNORM)) {
					_postOutput = {};
					return nullptr;
				}
			}

			if (technique.textures[0] && !ApplyColorCorrection(a_context, inputs, a_settings, a_frame))
				return nullptr;

			const render::FullscreenPass::Scope scope(_fullscreen, a_context, _output.rtv.get(), inputs.size.width, inputs.size.height);
			if (!scope.IsActive())
				return nullptr;
			// Resolve depth inside the isolated context so the game keeps its compute bindings.
			const bool needsDepth = technique.depth || (usePost && post.depth);
			auto* depth = needsDepth ? render::GetCinematicDepth(a_context, inputs.size) : nullptr;
			// A discarded pixel must never expose the previous frame.
			constexpr float clear[4]{};
			a_context->ClearRenderTargetView(_output.rtv.get(), clear);
			bool drawn = (!needsDepth || depth) && technique.Draw(a_context, inputs, depth);
			if (drawn && usePost) {
				auto* target = _postOutput.rtv.get();
				a_context->OMSetRenderTargets(1, &target, nullptr);
				a_context->ClearRenderTargetView(target, clear);
				// The first SDR pass sees the same image under both names.
				drawn = post.Draw(a_context, Inputs{ inputs.size, { _output.srv, _output.srv, {} } }, depth);
			}
			// Drop temporary views before Scope swaps back to the game.
			a_context->ClearState();
			return drawn ? (usePost ? _postOutput : _output).srv.get() : nullptr;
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
		Effect _post;
		render::FullscreenPass _fullscreen;
		Output _output;
		Output _postOutput;
		Output _corrected;
		winrt::com_ptr<ID3D11PixelShader> _correctionPS;
		winrt::com_ptr<ID3D11ComputeShader> _correctionCS;
		winrt::com_ptr<ID3D11Buffer> _params;
	};
}
