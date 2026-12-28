#pragma once

#include "Render/Extent.h"
#include "Utils/CSBuffer.h"

#include <d3d11.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <winrt/base.h>

namespace cs::render
{
	// Farthest-depth pyramid for conservative occlusion tests; padding is far.
	class HiZPyramid
	{
	public:
		// Throws on failure; the owner prefixes the timed pass names.
		void Create(ID3D11Device* a_device, std::string_view a_owner);

		// Unbinds what it binds; run it inside a ScopedContextState.
		void Build(ID3D11Device* a_device, ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_depth, Extent a_rendered);

		[[nodiscard]] ID3D11ShaderResourceView* SRV() const noexcept { return _texture ? _texture->srv.get() : nullptr; }
		// Base texels that hold rendered depth, with the partial tile kept.
		[[nodiscard]] DirectX::XMFLOAT2 UVScale() const noexcept { return _uvScale; }
		[[nodiscard]] std::uint32_t MipCount() const noexcept { return _texture ? _texture->desc.MipLevels : 0; }

	private:
		// Both match GrassHiZCS.hlsl and SPD.hlsl.
		static constexpr std::uint32_t kDownsample = 4;
		static constexpr std::uint32_t kTile = 64;
		static constexpr std::uint32_t kReducedMips = 6;

		void CreateTexture(ID3D11Device* a_device, std::uint32_t a_width, std::uint32_t a_height);

		winrt::com_ptr<ID3D11ComputeShader> _base;
		winrt::com_ptr<ID3D11ComputeShader> _reduce;
		winrt::com_ptr<ID3D11SamplerState> _sampler;
		std::unique_ptr<buffer::ConstantBuffer> _baseConstants;
		std::unique_ptr<buffer::ConstantBuffer> _reduceConstants;
		std::unique_ptr<buffer::Texture2D> _texture;
		winrt::com_ptr<ID3D11ShaderResourceView> _baseView;
		std::vector<winrt::com_ptr<ID3D11UnorderedAccessView>> _mipViews;
		DirectX::XMFLOAT2 _uvScale{};
		std::string _basePass;
		std::string _reducePass;
	};
}
