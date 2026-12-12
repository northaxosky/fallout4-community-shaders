#pragma once

#include "Render/Engine.h"

#include <cstdint>
#include <iterator>

#include <d3d11.h>

// Engine targets the raytraced features read and replace.
namespace cs::render::raytracing
{
	// NG/AE platform slots the reference integration (fo4test) reads; OG keeps the logical IDs.
	struct TargetSlot
	{
		std::uint32_t ngae;
		RE::BSGraphics::RenderTargetID og;
	};
	inline constexpr TargetSlot kSceneColor{ 4, RE::BSGraphics::RenderTargetID::kMainCopy };  // kMainTemp: the world's final color
	inline constexpr TargetSlot kMotionVectors{ 29, RE::BSGraphics::RenderTargetID::kGBufferMotionVectors };

	[[nodiscard]] inline RE::BSGraphics::RenderTarget* ResolveTarget(const TargetSlot& a_slot)
	{
		if (REX::FModule::IsRuntimeOG())
			return cs::engine::ResolveRenderTarget(a_slot.og);
		auto* data = RE::BSGraphics::GetRendererData();
		return data && a_slot.ngae < std::size(data->renderTargets) ? &data->renderTargets[a_slot.ngae] : nullptr;
	}

	[[nodiscard]] inline ID3D11Texture2D* TargetTexture(const TargetSlot& a_slot)
	{
		auto* target = ResolveTarget(a_slot);
		return target ? reinterpret_cast<ID3D11Texture2D*>(target->texture) : nullptr;
	}

	[[nodiscard]] inline D3D11_TEXTURE2D_DESC Describe(ID3D11Texture2D* a_texture)
	{
		D3D11_TEXTURE2D_DESC desc{};
		a_texture->GetDesc(&desc);
		return desc;
	}
}
