#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::grass_collision_shader
{
	// FO4: the prepass vertex shader bends grass; Skyrim targets the grass shader.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"GRASS_COLLISION",
		{ engine::ShaderInjectionTarget::kDeferredPrepass },
		{},
		engine::ShaderInjectionTarget::kCount,
		engine::ShaderStageBit(engine::ShaderStage::kVertex)
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "GrassCollision", kShaderDefines };
}
