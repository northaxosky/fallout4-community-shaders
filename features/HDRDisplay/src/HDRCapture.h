#pragma once

#include "Render/HdrCompose.h"
#include "Utils/CSBuffer.h"

#include <d3d11.h>

#include <memory>

namespace cs::features::hdr_display
{
	// Encodes a frame for a screenshot to read.
	class CaptureComposer
	{
	public:
		// a_source as R10 PQ or R8 gamma 2.2; null without the HDR container.
		[[nodiscard]] const buffer::Texture2D* Compose(
			ID3D11ShaderResourceView& a_source, const render::hdr::OutputSettings& a_settings);
		// A same-format copy of a_frame the caller may draw into.
		[[nodiscard]] const buffer::Texture2D* Copy(ID3D11DeviceContext& a_context, ID3D11Texture2D& a_frame);

	private:
		[[nodiscard]] static const buffer::Texture2D* Target(std::unique_ptr<buffer::Texture2D>& a_target,
			DXGI_FORMAT a_format, UINT a_width, UINT a_height, UINT a_bind, const char* a_name);

		std::unique_ptr<buffer::Texture2D> _sdr;
		std::unique_ptr<buffer::Texture2D> _hdr;
		std::unique_ptr<buffer::Texture2D> _frame;
	};
}
