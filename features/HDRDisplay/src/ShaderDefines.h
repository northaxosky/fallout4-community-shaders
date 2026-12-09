#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::hdr_display_shader
{
	// Imagespace branches at run time; UI clamps fp16 RT0; the sun gains nits.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"HDR_OUTPUT",
		{ engine::ShaderInjectionTarget::kImageSpace, engine::ShaderInjectionTarget::kEffect, engine::ShaderInjectionTarget::kBsSky }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "HDRDisplay", kShaderDefines };

	inline const engine::ScopedShaderDefine kDepthOfFieldSource{
		.name = "CLAMP_PAPER_WHITE",
		.target = engine::ShaderInjectionTarget::kImageSpace,
		.source = "ISHDR",
		.owner = &kShaderDefines
	};

	inline const engine::RegisterScopedShaderDefine kRegisterDepthOfFieldSource{ kDepthOfFieldSource };
}
