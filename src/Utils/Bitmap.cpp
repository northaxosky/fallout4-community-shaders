#include "Bitmap.h"

#include <DirectXTex.h>
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <format>
#include <stdexcept>

namespace cs::util
{
	DirectX::ScratchImage DecodeBitmap(const std::filesystem::path& a_path, unsigned a_limit)
	{
		const auto check = [&](HRESULT hr) {
			if (FAILED(hr))
				throw std::runtime_error(std::format("Could not decode {} ({:#x})", a_path.string(), static_cast<unsigned>(hr)));
		};
		// A render thread can leave COM between loads. DirectXTex caches its WIC
		// factory across calls, so keep the decoder and factory in this apartment.
		const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		if (apartment != RPC_E_CHANGED_MODE)
			check(apartment);
		struct Apartment
		{
			bool initialised;
			~Apartment()
			{
				if (initialised)
					CoUninitialize();
			}
		} scope{ SUCCEEDED(apartment) };
		Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
		check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf())));
		Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
		check(factory->CreateDecoderFromFilename(a_path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()));
		Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
		check(decoder->GetFrame(0, frame.GetAddressOf()));
		Microsoft::WRL::ComPtr<IWICBitmapSource> rgba;
		WICPixelFormatGUID format{};
		check(frame->GetPixelFormat(&format));
		const bool wide = format == GUID_WICPixelFormat48bppRGB || format == GUID_WICPixelFormat64bppRGBA ||
		                  format == GUID_WICPixelFormat16bppGray;
		check(WICConvertBitmapSource(wide ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppRGBA, frame.Get(), rgba.GetAddressOf()));

		UINT width{}, height{};
		check(rgba->GetSize(&width, &height));
		const auto limit = (std::min)(a_limit, static_cast<unsigned>(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION));
		if (!width || !height || width > limit || height > limit)
			throw std::runtime_error("Invalid bitmap dimensions for " + a_path.string());
		DirectX::ScratchImage image;
		check(image.Initialize2D(wide ? DXGI_FORMAT_R16G16B16A16_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1));
		const auto& plane = *image.GetImage(0, 0, 0);
		check(rgba->CopyPixels(nullptr, static_cast<UINT>(plane.rowPitch), static_cast<UINT>(plane.slicePitch), plane.pixels));
		return image;
	}
}
