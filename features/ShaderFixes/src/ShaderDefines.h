#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::shader_fixes
{
	// The sun glare fades in the sky VS, so the sky target pairs both stages.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"SHADER_FIXES",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kBsdfComposite, engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsWater, engine::ShaderInjectionTarget::kImageSpace, engine::ShaderInjectionTarget::kBsSky, engine::ShaderInjectionTarget::kEffect },
		{},
		{ engine::ShaderInjectionTarget::kBsSky }
	};

	// The prepass vertex shader writes the previous grass wind gust.
	inline const engine::ShaderDefineDeclaration kMotionVectorShaderDefines{
		"MOTION_VECTOR_FIXES",
		{ engine::ShaderInjectionTarget::kDeferredPrepass },
		{},
		{},
		engine::ShaderStageBit(engine::ShaderStage::kVertex)
	};

	inline constexpr std::string_view kMotionVectorContribution = "ShaderFixesMotionVectors";

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "ShaderFixes", kShaderDefines };
	inline const engine::RegisterShaderContribution kRegisterMotionVectors{ kMotionVectorContribution, kMotionVectorShaderDefines };
}
