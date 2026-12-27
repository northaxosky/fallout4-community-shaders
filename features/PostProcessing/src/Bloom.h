#pragma once

#include <d3d11.h>

#include <array>

namespace cs::features::post_processing
{
	// FO4 skips unused mips. Keep the store that rounds a fractional weight before filtering.
	constexpr UINT BloomLevels(UINT a_available, const std::array<float, 8>& a_weights)
	{
		UINT levels = a_available;
		while (levels > 1 && a_weights[levels - 2] == 0)
			--levels;
		return levels > 1 && levels < a_available && a_weights[levels - 2] != 1 ? levels + 1 : levels;
	}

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
