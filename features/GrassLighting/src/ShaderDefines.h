#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::grass_lighting_shader
{
	// The prepass pixel shader reads canopy interpolants from its vertex shader.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"GRASS_LIGHTING",
		{ engine::ShaderInjectionTarget::kDeferredPrepass },
		{},
		{ engine::ShaderInjectionTarget::kDeferredPrepass }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "GrassLighting", kShaderDefines };
}
