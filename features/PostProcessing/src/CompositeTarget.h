#pragma once

#include "Render/Extent.h"

#include <algorithm>
#include <d3d11.h>
#include <winrt/base.h>

namespace cs::features::post_processing
{
	// PS b3 has one free word. D3D11 dimensions fit in 16 bits per axis.
	inline unsigned CompositeTarget(ID3D11DeviceContext* context, render::Extent camera = {}) noexcept
	{
		static_assert(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION < 65536);
		if (camera.IsValid())
			return camera.width | (camera.height << 16);

		winrt::com_ptr<ID3D11RenderTargetView> view;
		context->OMGetRenderTargets(1, view.put(), nullptr);
		if (!view)
			return 0;
		D3D11_RENDER_TARGET_VIEW_DESC target{};
		view->GetDesc(&target);
		if (target.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D)
			return 0;
		winrt::com_ptr<ID3D11Resource> resource;
		view->GetResource(resource.put());
		const auto texture = resource.try_as<ID3D11Texture2D>();
		if (!texture)
			return 0;
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		const UINT mip = target.Texture2D.MipSlice;
		return (std::max)(1u, desc.Width >> mip) | ((std::max)(1u, desc.Height >> mip) << 16);
	}
}
