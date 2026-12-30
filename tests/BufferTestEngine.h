#pragma once

#include <d3d11.h>

// Supply the two renderer pointers used by CSBuffer without loading the game.
namespace RE::BSGraphics
{
	struct RendererData
	{
		ID3D11Device* device;
		ID3D11DeviceContext* context;
	};

	inline RendererData* GetRendererData()
	{
		static RendererData data{};
		return &data;
	}

	class Context;
	inline Context* GetGlobalContext() noexcept { return nullptr; }
}

namespace DX
{
	inline void ThrowIfFailed(HRESULT a_result)
	{
		if (FAILED(a_result))
			throw a_result;
	}
}
