#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::effects
{
	// Keep the cinematic pass available when a lighting target is disabled.
	inline constexpr std::string_view kEnvironmentName = "Effects11Environment";
	inline const engine::ShaderDefineDeclaration kAmbientDefines{
		"EFFECTS11_ENVIRONMENT",
		{ engine::ShaderInjectionTarget::kBsdfLight, engine::ShaderInjectionTarget::kDfTiledLighting,
			engine::ShaderInjectionTarget::kBsdfComposite }
	};

	inline const engine::RegisterShaderContribution kRegisterEnvironment{ kEnvironmentName, kAmbientDefines };
	inline constexpr std::string_view kFlareName = "Effects11Flare";
	inline const engine::ShaderDefineDeclaration kFlareDefines{
		"EFFECTS11_FLARE", { engine::ShaderInjectionTarget::kImageSpace }
	};
	inline const engine::RegisterShaderContribution kRegisterFlare{ kFlareName, kFlareDefines };
	inline constexpr std::string_view kWetName = "Effects11Wet";
	inline const engine::ShaderDefineDeclaration kWetDefines{
		"EFFECTS11_WET", { engine::ShaderInjectionTarget::kDeferredPrepass }
	};
	inline const engine::RegisterShaderContribution kRegisterWet{ kWetName, kWetDefines };
	inline constexpr std::string_view kWaterName = "Effects11Water";
	inline const engine::ShaderDefineDeclaration kWaterDefines{
		"EFFECTS11_WATER", { engine::ShaderInjectionTarget::kBsWater }
	};
	inline const engine::RegisterShaderContribution kRegisterWater{ kWaterName, kWaterDefines };
	// Streak length changes vertices before interpolation.
	inline constexpr std::string_view kMaterialName = "Effects11Materials";
	inline const engine::ShaderDefineDeclaration kMaterialDefines{
		"EFFECTS11_MATERIALS", { engine::ShaderInjectionTarget::kEffect },
		{}, { engine::ShaderInjectionTarget::kEffect }
	};
	inline const engine::RegisterShaderContribution kRegisterMaterials{ kMaterialName, kMaterialDefines };
	inline constexpr std::string_view kCloudName = "Effects11Clouds";
	inline const engine::ShaderDefineDeclaration kCloudDefines{
		"EFFECTS11_CLOUDS", { engine::ShaderInjectionTarget::kBsSky },
		{}, { engine::ShaderInjectionTarget::kBsSky }
	};
	inline const engine::RegisterShaderContribution kRegisterClouds{ kCloudName, kCloudDefines };
}
