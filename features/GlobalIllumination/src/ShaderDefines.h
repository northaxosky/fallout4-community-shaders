#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::global_illumination
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"RTGI", { engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsdfComposite }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "GlobalIllumination", kShaderDefines };
}
