#pragma once

#include "PostProcessingValues.h"
#include "Utils/ShaderInclude.h"

#include <d3d11.h>
#include <memory>

namespace cs::features::post_processing
{
	struct FlareParameters
	{
		float outputWidth, outputHeight, inputWidth, inputHeight;
		float threshold, range, ghosts, chroma;
		float halo, radius, width, compression;
		float haloChroma, intensity;
		UINT resolution, mask;
		std::array<float, 3> tint;
		float kernel;
		float aspect;
		int blades;
		float rotation, padScale;
		UINT enabled;
		float aperture;
		UINT disableThreshold;
		float padding;
		std::array<std::array<float, 4>, 8> colors;
		std::array<float, 8> scales, kernels;

		static FlareParameters From(const Settings&, const CameraOptics&, UINT width, UINT height);
	};
	static_assert(offsetof(FlareParameters, enabled) == 96 && offsetof(FlareParameters, disableThreshold) == 104);
	static_assert(sizeof(FlareParameters) == 304 && offsetof(FlareParameters, colors) == 112 && offsetof(FlareParameters, kernel) == 76);

	class FlareConvolution
	{
	public:
		FlareConvolution(ID3D11Device*, UINT, const std::filesystem::path& root = util::kDefaultShaderRoot);
		~FlareConvolution();
		ID3D11ShaderResourceView* Convolved() const noexcept;
		unsigned Draw(ID3D11DeviceContext*, ID3D11ShaderResourceView*, ID3D11UnorderedAccessView*, FlareParameters, bool ultra);

	private:
		struct Pipeline;
		std::unique_ptr<Pipeline> pipeline;
	};
}
