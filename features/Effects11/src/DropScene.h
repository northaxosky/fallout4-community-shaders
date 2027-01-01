#pragma once

#include <cstdint>
#include <d3d11.h>
#include <winrt/base.h>

namespace cs::features::effects
{
	// A rain draw cannot read the colour target it is blending into.
	class DropScene
	{
	public:
		bool Capture(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_source, UINT a_width, UINT a_height, std::uint64_t a_frame);
		ID3D11ShaderResourceView* Get(std::uint64_t a_frame) const { return _frame == a_frame ? _view.get() : nullptr; }

	private:
		winrt::com_ptr<ID3D11Texture2D> _texture;
		winrt::com_ptr<ID3D11ShaderResourceView> _view;
		std::uint64_t _frame = UINT64_MAX;
	};
}
