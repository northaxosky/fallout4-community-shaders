#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::effects11
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"FO4_EFFECTS11",
		{ engine::ShaderInjectionTarget::kImageSpace }
	};
	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "Effects11", kShaderDefines };
}
