#pragma once

#include "Render/Engine.h"

#include <d3d11.h>

// Engine targets the raytraced features read and replace.
namespace cs::render::raytracing
{
	inline constexpr auto kSceneColor = RE::BSGraphics::RenderTargetID::kMain;

	[[nodiscard]] inline D3D11_TEXTURE2D_DESC Describe(ID3D11Texture2D* a_texture)
	{
		D3D11_TEXTURE2D_DESC desc{};
		a_texture->GetDesc(&desc);
		return desc;
	}
}
