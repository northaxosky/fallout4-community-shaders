#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::sss
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"SCREEN_SPACE_SHADOWS", { engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "ScreenSpaceShadows", kShaderDefines };
}
