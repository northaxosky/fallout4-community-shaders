#pragma once

#include <algorithm>
#include <array>
#include <string_view>

namespace cs::feature_config
{
	inline constexpr auto kAllFeatureKeys = std::to_array<std::string_view>({ "ScreenSpaceGI",
		"SubsurfaceScattering",
		"HairSpecular",
		"Skin",
		"Skylighting",
		"LightLimitFix",
		"VanillaPBR",
		"DynamicCubemaps",
		"ImageBasedLighting",
		"WaterEffects",
		"WetnessEffects",
		"RealRain",
		"UnifiedWater",
		"ScreenSpaceShadows",
		"TerrainShadows",
		"SkySync",
		"VolumetricShadows",
		"CloudShadows",
		"LODBlending",
		"TerrainVariation",
		"TerrainBlending",
		"Wind",
		"GrassCollision",
		"GrassLighting",
		"GrassOptimizations",
		"ExtendedMaterials",
		"TruePBR",
		"ShaderFixes",
		"PathTracing",
		"Upscaling",
		"FrameGeneration",
		"HDRDisplay",
		"PerformanceOverlay",
		"PostProcessing",
		"RenderDoc",
		"Screenshot",
		"RemoteControl",
		"CSEditor" });

	// Activation follows this order, and IBL fails to load before Dynamic Cubemaps.
	static_assert(std::ranges::find(kAllFeatureKeys, "DynamicCubemaps") < std::ranges::find(kAllFeatureKeys, "ImageBasedLighting"));
}
