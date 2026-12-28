#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::grass_optimizations_shader
{
	// The prepass vertex shader applies the fade the cull stores per clump.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"GRASS_OPTIMIZATIONS",
		{ engine::ShaderInjectionTarget::kDeferredPrepass },
		{},
		{},
		engine::ShaderStageBit(engine::ShaderStage::kVertex)
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "GrassOptimizations", kShaderDefines };
}
