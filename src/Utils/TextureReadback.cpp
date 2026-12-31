#include "Utils/TextureReadback.h"

#include <algorithm>

namespace cs::util
{
	winrt::com_ptr<ID3D11Texture2D> CopyTextureOut(ID3D11Device* a_device, ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_view, std::uint32_t a_maxSize, D3D11_TEXTURE2D_DESC& a_desc)
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		a_view->GetDesc(&view);
		if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
			return nullptr;
		winrt::com_ptr<ID3D11Resource> resource;
		a_view->GetResource(resource.put());
		const auto texture = resource.try_as<ID3D11Texture2D>();
		texture->GetDesc(&a_desc);
		const auto levels = a_desc.MipLevels;
		auto mip = view.Texture2D.MostDetailedMip;
		while (mip + 1 < levels && std::max(a_desc.Width, a_desc.Height) >> mip > a_maxSize)
			++mip;
		a_desc.Width = std::max(a_desc.Width >> mip, 1u);
		a_desc.Height = std::max(a_desc.Height >> mip, 1u);
		a_desc.MipLevels = 1;
		a_desc.ArraySize = 1;
		a_desc.Format = view.Format;
		a_desc.Usage = D3D11_USAGE_STAGING;
		a_desc.BindFlags = 0;
		a_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		a_desc.MiscFlags = 0;
		winrt::com_ptr<ID3D11Texture2D> staging;
		if (FAILED(a_device->CreateTexture2D(&a_desc, nullptr, staging.put())))
			return nullptr;
		a_context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, texture.get(), mip, nullptr);
		return staging;
	}

	DirectX::ScratchImage DecodeRgba8(const DirectX::Image& a_image)
	{
		auto stored = a_image;
		stored.format = DirectX::MakeLinear(a_image.format);
		DirectX::ScratchImage decoded;
		if (stored.format == DXGI_FORMAT_R8G8B8A8_UNORM)
			static_cast<void>(decoded.InitializeFromImage(stored));
		else if (DirectX::IsCompressed(stored.format))
			static_cast<void>(DirectX::Decompress(stored, DXGI_FORMAT_R8G8B8A8_UNORM, decoded));
		else
			static_cast<void>(DirectX::Convert(stored, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, decoded));
		return decoded;
	}
}
