#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::skin_shader
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"CS_SKIN",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsdfComposite }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "Skin", kShaderDefines };
}
