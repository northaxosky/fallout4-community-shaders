#pragma once

#include <DirectXTex.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <cstdint>

namespace cs::util
{
	// Copies the first mip within a_maxSize; a_desc describes the copy.
	[[nodiscard]] winrt::com_ptr<ID3D11Texture2D> CopyTextureOut(ID3D11Device* a_device, ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_view, std::uint32_t a_maxSize, D3D11_TEXTURE2D_DESC& a_desc);
	// The stored bytes as RGBA8, sRGB not converted; empty on failure.
	[[nodiscard]] DirectX::ScratchImage DecodeRgba8(const DirectX::Image& a_image);
}
