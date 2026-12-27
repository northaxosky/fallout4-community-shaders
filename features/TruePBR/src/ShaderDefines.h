#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::true_pbr
{
	// No debug define: views are a uniform branch, so no recompile.
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"FO4_TRUE_PBR",
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsdfLight,
			engine::ShaderInjectionTarget::kDfTiledLighting, engine::ShaderInjectionTarget::kBsdfComposite,
			engine::ShaderInjectionTarget::kBsLighting },
		{},
		// The encoded vertex color is an interpolator the native stages lack.
		{ engine::ShaderInjectionTarget::kDeferredPrepass, engine::ShaderInjectionTarget::kBsLighting }
	};

	// Only the forward PBR branch reads these, so their features claim no target.
	inline const engine::ShaderDefineDeclaration kForwardCubemapShaderDefines{ "DYNAMIC_CUBEMAPS", { engine::ShaderInjectionTarget::kBsLighting } };
	inline const engine::ShaderDefineDeclaration kForwardParallaxShaderDefines{ "EXTENDED_MATERIALS", { engine::ShaderInjectionTarget::kBsLighting } };

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "TruePBR", kShaderDefines };
	inline const engine::RegisterShaderContribution kRegisterForwardCubemaps{ "TruePBRForwardCubemaps", kForwardCubemapShaderDefines };
	inline const engine::RegisterShaderContribution kRegisterForwardParallax{ "TruePBRForwardParallax", kForwardParallaxShaderDefines };
}
