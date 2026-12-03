#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::shader_fixes
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"SHADER_FIXES", { engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kBsdfComposite, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsWater, engine::ShaderInjectionTarget::kImageSpace }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "ShaderFixes", kShaderDefines };
}
