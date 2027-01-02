#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::terrain_shader
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"TERRAIN_SHADOWS",
		{ engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDistantTree,
			engine::ShaderInjectionTarget::kBsWater, engine::ShaderInjectionTarget::kEffect, engine::ShaderInjectionTarget::kBsdfComposite },
		"TERRAIN_SHADOWS_FULLSCREEN_DEBUG"
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "TerrainShadows", kShaderDefines };

	// Forward receivers still work without ownership of the deferred prepass.
	inline const engine::ShaderDefineDeclaration kLodDepthDefines{
		"TERRAIN_SHADOWS_LOD_DEPTH", { engine::ShaderInjectionTarget::kDeferredPrepass }
	};
	inline constexpr std::string_view kLodDepthContribution = "TerrainShadowsLodDepth";
	inline const engine::RegisterShaderContribution kRegisterLodDepth{ kLodDepthContribution, kLodDepthDefines };
}
