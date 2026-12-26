#pragma once

#include <d3d11.h>

namespace cs::features::post_processing
{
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
