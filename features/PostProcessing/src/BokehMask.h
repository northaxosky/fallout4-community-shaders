#pragma once

#include <DirectXMath.h>
#include <array>
#include <d3d11.h>
#include <filesystem>
#include <string>
#include <wrl/client.h>

namespace cs::features::post_processing
{
	// Hold only the selected aperture. The procedural path needs no image.
	struct BokehMask
	{
		bool Update(ID3D11DeviceContext* context, unsigned shape, const std::string& custom, const std::filesystem::path& shaders);
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
		std::array<DirectX::XMFLOAT4, 120> samples{};
		float scale = 1;
		float radius = 1;

	private:
		unsigned _shape{};
		std::string _custom;
	};
}
