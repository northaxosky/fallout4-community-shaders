#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::wetness_effects
{
	// Skinned prepass PS read the bind pose from their VS.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"WETNESS_EFFECTS",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsdfComposite, engine::ShaderInjectionTarget::kBsWater },
		{},
		{ engine::ShaderInjectionTarget::kDeferredPrepass }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "WetnessEffects", kShaderDefines };
}
