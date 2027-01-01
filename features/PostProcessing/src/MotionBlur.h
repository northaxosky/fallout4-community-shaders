#pragma once
#include "PostProcessingValues.h"
#include "Render/ComputePasses.h"

namespace cs::features::post_processing
{
	class MotionBlur
	{
	public:
		MotionBlur();
		ID3D11ShaderResourceView* Draw(ID3D11DeviceContext*, render::ComputePasses&, ID3D11ShaderResourceView*, const Settings&, UINT, UINT);

	private:
		struct Reduction
		{
			std::array<float, 4> velocity;
			std::array<float, 4> resolution;
		};
		struct Blur
		{
			std::array<float, 4> velocity;
			unsigned samples;
			unsigned padding[3]{};
		};
		static_assert(sizeof(Reduction) == 32 && sizeof(Blur) == 32);
		buffer::CachedConstantBuffer<Reduction> reduction;
		buffer::CachedConstantBuffer<Blur> blur;
		winrt::com_ptr<ID3D11ComputeShader> horizontal, vertical, neighbor, filter;
		std::unique_ptr<buffer::Texture2D> strips, tiles, neighbors, output;
	};
}
