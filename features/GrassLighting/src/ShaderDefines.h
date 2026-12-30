#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::grass_lighting_shader
{
	// The prepass pairs its canopy interpolants; the light passes dim each clump.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"GRASS_LIGHTING",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting },
		{},
		{ engine::ShaderInjectionTarget::kDeferredPrepass }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "GrassLighting", kShaderDefines };
}
