#include "DropScene.h"

#include "Render/RendererContext.h"

namespace cs::features::effects
{
	bool DropScene::Capture(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_source, UINT a_width, UINT a_height, std::uint64_t a_frame)
	{
		_frame = UINT64_MAX;
		if (!a_context || !a_source || !a_width || !a_height)
			return false;
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		a_source->GetDesc(&view);
		if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip != 0)
			return false;
		winrt::com_ptr<ID3D11Resource> resource;
		a_source->GetResource(resource.put());
		const auto source = resource.try_as<ID3D11Texture2D>();
		if (!source || source.get() == _texture.get())
			return false;
		D3D11_TEXTURE2D_DESC desc{}, current{};
		source->GetDesc(&desc);
		if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1 || a_width > desc.Width || a_height > desc.Height)
			return false;
		if (_texture)
			_texture->GetDesc(&current);
		if (current.Width != a_width || current.Height != a_height || current.Format != view.Format) {
			winrt::com_ptr<ID3D11Device> device;
			a_context->GetDevice(device.put());
			D3D11_TEXTURE2D_DESC copy{ a_width, a_height, 1, 1, view.Format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> input;
			if (FAILED(device->CreateTexture2D(&copy, nullptr, texture.put())) ||
				FAILED(device->CreateShaderResourceView(texture.get(), nullptr, input.put())))
				return false;
			_texture = std::move(texture);
			_view = std::move(input);
		}
		const D3D11_BOX box{ 0, 0, 0, a_width, a_height, 1 };
		const engine::OMScope om(a_context);
		a_context->CopySubresourceRegion(_texture.get(), 0, 0, 0, 0, source.get(), 0, &box);
		_frame = a_frame;
		return true;
	}
}
