#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::hair_specular_shader
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"CS_HAIR",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsdfComposite }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "HairSpecular", kShaderDefines };
}
