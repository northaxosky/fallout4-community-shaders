#include "Render/GBufferViews.h"

#include "Render/Engine.h"
#include "Render/ShaderInjection.h"
#include "Render/SubstrateSlots.h"

#include <array>

namespace cs::engine
{
	void BindGBufferViews(ID3D11DeviceContext* a_context) noexcept
	{
		using enum RE::BSGraphics::RenderTargetID;
		const std::array<ID3D11ShaderResourceView*, render::kGBufferViewSlot.count> views{
			GetRenderTargetSRV(kGBufferAlbedoSpecular),
			GetRenderTargetSRV(kGBufferNormal),
			GetRenderTargetSRV(kGBufferAmbient),
			GetRenderTargetSRV(kGBufferEmissive)
		};
		BindInjectionShaderResources(a_context, render::kGBufferViewSlot.first, render::kGBufferViewSlot.count, views.data());
	}

	void BindGBufferEnvironmentView(ID3D11DeviceContext* a_context) noexcept
	{
		auto* environment = GetRenderTargetSRV(RE::BSGraphics::RenderTargetID::kGBufferEnvironment);
		BindInjectionShaderResources(a_context, render::kGBufferEnvironmentSlot.first, 1, &environment);
	}
}
