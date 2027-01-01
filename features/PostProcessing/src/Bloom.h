#pragma once

#include <d3d11.h>

#include <algorithm>
#include <array>
#include <utility>
#include <winrt/base.h>

namespace cs::features::post_processing
{
	// FO4 skips unused mips. Keep the store that rounds a fractional weight before filtering.
	constexpr UINT BloomLevels(UINT a_available, const std::array<float, 8>& a_weights)
	{
		// With just the threshold and first mip Skyrim has no upsample to apply the weights.
		if (a_available <= 2)
			return a_available;
		const auto count = (std::min)(a_available, static_cast<UINT>(a_weights.size() + 1));
		UINT levels = count;
		while (levels > 1 && a_weights[levels - 2] == 0)
			--levels;
		return levels > 1 && levels < count && a_weights[levels - 2] != 1 ? levels + 1 : levels;
	}

	// Views expose just one mip. Adjacent levels share storage but never overlap.
	struct BloomPass
	{
		struct Level
		{
			D3D11_VIEWPORT viewport{};
			winrt::com_ptr<ID3D11RenderTargetView> target;
			winrt::com_ptr<ID3D11ShaderResourceView> view;
		};

		winrt::com_ptr<ID3D11PixelShader> threshold, first, down, up;
		winrt::com_ptr<ID3D11BlendState> blend;
		std::array<Level, 9> levels;
		bool blocked{};

		void ReleaseTargets() noexcept
		{
			levels = {};
			blocked = false;
		}

		HRESULT CreateBlend(ID3D11Device* a_device)
		{
			// PS_Upsample scales the coarser input. Scale the current mip at the blend unit.
			D3D11_BLEND_DESC desc{};
			desc.RenderTarget[0] = { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_BLEND_FACTOR, D3D11_BLEND_OP_ADD,
				D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
			return a_device->CreateBlendState(&desc, blend.put());
		}

		HRESULT Resize(ID3D11Device* a_device, UINT a_width, UINT a_height, UINT a_count, DXGI_FORMAT a_format)
		{
			if (!a_width || !a_height || !a_count || a_count > levels.size())
				return E_INVALIDARG;
			// Suppress repeated allocation attempts at this size. Keep the old
			// views intact until the last view of the replacement succeeds.
			blocked = true;
			D3D11_TEXTURE2D_DESC desc{ a_width, a_height, a_count, 1, a_format, { 1, 0 }, D3D11_USAGE_DEFAULT,
				D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET };
			winrt::com_ptr<ID3D11Texture2D> texture;
			if (const auto hr = a_device->CreateTexture2D(&desc, nullptr, texture.put()); FAILED(hr))
				return hr;

			decltype(levels) next;
			for (UINT i = 0; i < a_count; ++i) {
				auto& level = next[i];
				level.viewport = { 0, 0, float((std::max)(1u, a_width >> i)), float((std::max)(1u, a_height >> i)), 0, 1 };
				D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
				srv.Format = a_format;
				srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
				srv.Texture2D = { i, 1 };
				if (const auto hr = a_device->CreateShaderResourceView(texture.get(), &srv, level.view.put()); FAILED(hr))
					return hr;
				D3D11_RENDER_TARGET_VIEW_DESC rtv{};
				rtv.Format = a_format;
				rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
				rtv.Texture2D.MipSlice = i;
				if (const auto hr = a_device->CreateRenderTargetView(texture.get(), &rtv, level.target.put()); FAILED(hr))
					return hr;
			}
			levels = std::move(next);
			blocked = false;
			return S_OK;
		}

		// The caller supplies the isolated fullscreen state and two constants prepared before drawing.
		HRESULT Draw(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_scene, ID3D11Buffer* a_common,
			ID3D11Buffer* a_coarsest, const std::array<float, 8>& a_weights, UINT a_count) const noexcept
		{
			if (blocked || a_count < 2 || a_count > levels.size() || !levels[a_count - 1].target)
				return E_INVALIDARG;
			const auto draw = [&](UINT i, ID3D11PixelShader* shader, ID3D11ShaderResourceView* scene, ID3D11ShaderResourceView* source) {
				const auto& level = levels[i];
				auto* target = level.target.get();
				a_context->OMSetRenderTargets(1, &target, nullptr);
				a_context->RSSetViewports(1, &level.viewport);
				ID3D11ShaderResourceView* inputs[]{ scene, source };
				a_context->PSSetShaderResources(0, 2, inputs);
				a_context->PSSetShader(shader, nullptr, 0);
				a_context->Draw(3, 0);
			};
			a_context->OMSetBlendState(nullptr, nullptr, UINT_MAX);
			a_context->PSSetConstantBuffers(1, 1, &a_common);
			draw(0, threshold.get(), a_scene, nullptr);
			for (UINT i = 1; i < a_count; ++i)
				draw(i, i == 1 ? first.get() : down.get(), nullptr, levels[i - 1].view.get());

			// The last downsample read the first level we are about to write.
			ID3D11ShaderResourceView* empty[2]{};
			a_context->PSSetShaderResources(0, 2, empty);
			for (UINT i = a_count - 2; i > 0; --i) {
				const float value = a_weights[i - 1];
				const float factor[]{ value, value, value, 0 };
				a_context->OMSetBlendState(blend.get(), factor, UINT_MAX);
				auto* constants = i == a_count - 2 ? a_coarsest : a_common;
				a_context->PSSetConstantBuffers(1, 1, &constants);
				draw(i, up.get(), nullptr, levels[i + 1].view.get());
			}
			a_context->PSSetShaderResources(0, 2, empty);
			a_context->OMSetRenderTargets(0, nullptr, nullptr);
			return S_OK;
		}
	};

	// Keep the zero border for all levels, including the final upsample in the composite.
	inline constexpr D3D11_SAMPLER_DESC kBloomSampler{
		.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR,
		.AddressU = D3D11_TEXTURE_ADDRESS_BORDER,
		.AddressV = D3D11_TEXTURE_ADDRESS_BORDER,
		.AddressW = D3D11_TEXTURE_ADDRESS_BORDER,
		.MaxAnisotropy = 1,
		.ComparisonFunc = D3D11_COMPARISON_NEVER,
		.MaxLOD = D3D11_FLOAT32_MAX
	};
}
