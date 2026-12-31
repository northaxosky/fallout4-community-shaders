#pragma once

#include "Settings/SettingsSchema.h"

#include <cstdint>

namespace cs::features::real_rain
{
	inline constexpr float kMinRainRate = 0.5f;
	inline constexpr float kMaxRainRate = 100.0f;

	struct Settings
	{
		float RainRate = 12.5f;
		float WindSensitivity = 1.0f;
		float MotionStretch = 0.9f;
		float MotionTransparency = 0.0f;
		float RainVisibility = 48.0f;
		float RainVisibilityFactor = 1.0f;
		float RainContrast = 1.5f;
		std::int32_t DropDensity = 8;
		bool Gusts = false;
		float WindGusts = 1.0f;
		bool Layers = false;
		float ShellVisibility = 2.0f;
		float ShellDensity = 0.25f;
		std::int32_t ShellQuality = 2;
		bool Curtains = false;
		float CurtainAmount = 1.0f;
		float CurtainStrength = 10.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "RainRate", "Rain Rate", &Settings::RainRate, settings::Range{ kMinRainRate, kMaxRainRate } }.Help("How hard it rains, in mm per hour. 1 is drizzle, 25 is heavy, 50 is a downpour."),
			settings::Field{ "WindSensitivity", "Wind Sensitivity", &Settings::WindSensitivity, settings::Range{ 0.25f, 4.0f } }.Help("How far the wind slants the rain. Higher is more."),
			settings::Field{ "MotionStretch", "Motion Stretch", &Settings::MotionStretch, settings::Range{ 0.01f, 3.0f } }.Help("Low gives round drops, high gives long streaks."),
			settings::Field{ "MotionTransparency", "Motion Transparency", &Settings::MotionTransparency, settings::Range{ 0.0f, 1.0f } }.Help("Higher makes the drops easier to see through."),
			settings::Field{ "RainVisibility", "Rain Visibility", &Settings::RainVisibility, settings::Range{ 1.0f, 256.0f } }.Help("How easy nearby drops are to see. 1 is realistic but almost invisible. Rain needs more by day than at night."),
			settings::Field{ "RainVisibilityFactor", "Rain Visibility Factor", &Settings::RainVisibilityFactor, settings::Range{ 0.25f, 16.0f } }.Help("Makes rain easier to see, day and night alike."),
			settings::Field{ "RainContrast", "Rain Contrast", &Settings::RainContrast, settings::Range{ 1.0f, 3.0f } }.Help("Makes drops stand out more against the sky. 1 is realistic."),
			settings::Field{ "DropDensity", "Drop Density", &Settings::DropDensity, settings::Range{ 1, 16 } }.Help("How many nearby drops there are in heavy rain. More costs a little GPU time."),
			settings::Field{ "Gusts", "Enable Gusts", &Settings::Gusts }.Help("Wind blows the rain past in waves. Costs some GPU time."),
			settings::Field{ "WindGusts", "Gust Strength", &Settings::WindGusts, settings::Range{ 0.0f, 2.0f } }.Help("How strong the waves of rain are. Windy weather makes them stronger."),
			settings::Field{ "Layers", "Enable Shells (Intensive)", &Settings::Layers }.Help("Fills the air with fine rain, from faint streaks nearby to gray haze far away. Costs a lot of GPU time, most at high resolutions."),
			settings::Field{ "ShellVisibility", "Shell Visibility", &Settings::ShellVisibility, settings::Range{ 1.0f, 6.0f } }.Help("How easy the fine rain is to see. 1 is realistic. It needs more by day than at night."),
			settings::Field{ "ShellDensity", "Shell Density", &Settings::ShellDensity, settings::Range{ 0.05f, 1.0f } }.Help("How much fine rain there is. Lower is thinner and less grainy."),
			settings::Field{ "ShellQuality", "Shell Quality", &Settings::ShellQuality, settings::Range{ 0, 2 } }.Help("Higher shows more separate streaks. Lower is faster and hazier."),
			settings::Field{ "Curtains", "Rain Curtains", &Settings::Curtains }.Help("Sheets of heavy rain that move across the land far away. Only in strong thunderstorms."),
			settings::Field{ "CurtainAmount", "Curtain Amount", &Settings::CurtainAmount, settings::Range{ 0.25f, 2.6f } }.Help("How many rain curtains there are. 1 gives a few in view."),
			settings::Field{ "CurtainStrength", "Curtain Strength", &Settings::CurtainStrength, settings::Range{ 2.0f, 60.0f } }.Help("How thick each curtain is. High values look solid and dark.") }
	};
}
