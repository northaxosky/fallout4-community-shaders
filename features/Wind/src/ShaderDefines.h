#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::wind_shader
{
	// FO4: the prepass vertex shader sways grass; Skyrim targets the grass cull.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"GRASS_WIND",
		{ engine::ShaderInjectionTarget::kDeferredPrepass },
		{},
		{},
		engine::ShaderStageBit(engine::ShaderStage::kVertex)
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "Wind", kShaderDefines };
}
