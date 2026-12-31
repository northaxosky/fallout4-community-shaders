#pragma once

#include "Settings/SettingsSchema.h"

#include <cstdint>

namespace cs::features::image_based_lighting
{
	// Upstream IBL::Settings without static IBL and the world-map toggle.
	struct Settings
	{
		// Scene-only; the framework enabled state gates the feature.
		bool EnableIBL = true;
		bool PreserveFogLuminance = false;
		float DALCAmount = 1.0f;
		float EnvIBLScale = 1.0f;
		float SkyIBLScale = 1.0f;
		float EnvIBLSaturation = 1.0f;
		float SkyIBLSaturation = 1.0f;
		float FogAmount = 0.0f;
		// 0: Luminance Ratio, 1: Color Ratio, 2: DALC + Sky, 3: DALC + Sky (Directional)
		std::uint32_t DALCMode = 2;
		bool EnableReflectionFallback = true;
		float ReflectionFallbackDistance = 1024.0f;
		bool DisableInLoadingScreen = true;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "EnvIBLScale", "Env IBL Scale", &Settings::EnvIBLScale, settings::Range{ 0.0f, 10.0f } }.Help("How much light comes from the surroundings."),
			settings::Field{ "SkyIBLScale", "Sky IBL Scale", &Settings::SkyIBLScale, settings::Range{ 0.0f, 10.0f } }.Help("How much light comes from the sky."),
			settings::Field{ "EnvIBLSaturation", "Env IBL Saturation", &Settings::EnvIBLSaturation, settings::Range{ 0.0f, 2.0f } }.Help("How colorful the light from the surroundings is."),
			settings::Field{ "SkyIBLSaturation", "Sky IBL Saturation", &Settings::SkyIBLSaturation, settings::Range{ 0.0f, 2.0f } }.Help("How colorful the light from the sky is."),
			settings::Field{ "DALCAmount", "DALC Amount", &Settings::DALCAmount, settings::Range{ 0.0f, 1.0f } }.Help("Matches the brightness to the game's own ambient light. 0 is no matching, 1 is a full match."),
			settings::Field{ "DALCMode", "DALC Mode", &Settings::DALCMode, settings::Range{ 0u, 3u } }.Help(
				"How the new light mixes with the game's own (DALC). The Ratio modes match its brightness, and Color Ratio keeps its tint too. The Sky modes add sky light on top. Directional also lets Skylighting darken the game's own light."),
			settings::Field{ "EnableReflectionFallback", "Reflection Cubemap Distance Fallback", &Settings::EnableReflectionFallback }.Help("Uses only sky light in the distance."),
			settings::Field{ "ReflectionFallbackDistance", "Reflection Fallback Distance", &Settings::ReflectionFallbackDistance, settings::Range{ 0.0f, 100000.0f } }.Help("From this distance on, only sky light is used."),
			settings::Field{ "FogAmount", "Fog Mix", &Settings::FogAmount, settings::Range{ 0.0f, 1.0f } }.Help("Tints fog with the surrounding light. 0 is the game's fog, 1 is fully tinted."),
			settings::Field{ "PreserveFogLuminance", "Preserve Fog Luminance", &Settings::PreserveFogLuminance }.Help("Keeps fog as bright as before when Fog Mix tints it."),
			settings::Field{ "DisableInLoadingScreen", "Disable in loading screens", &Settings::DisableInLoadingScreen }.Help("Also off in the main menu.") }
	};

	inline constexpr settings::Schema kSceneSchema{
		std::tuple_cat(
			kSchema.fields,
			std::tuple{ settings::Field{ "EnableIBL", "Enable IBL", &Settings::EnableIBL } })
	};
}
