#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::shader_fixes
{
	// The sun glare fades in the sky VS, so the sky target pairs both stages.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"SHADER_FIXES",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kBsdfComposite, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsWater, engine::ShaderInjectionTarget::kImageSpace, engine::ShaderInjectionTarget::kBsSky },
		{},
		{ engine::ShaderInjectionTarget::kBsSky }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "ShaderFixes", kShaderDefines };
}
