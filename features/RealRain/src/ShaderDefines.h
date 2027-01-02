#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::real_rain_shader
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"REAL_RAIN",
		{ engine::ShaderInjectionTarget::kEffect },
		{},
		{ engine::ShaderInjectionTarget::kEffect }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "RealRain", kShaderDefines };
}
