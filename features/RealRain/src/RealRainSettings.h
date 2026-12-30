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
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "RainRate", "Rain Rate", &Settings::RainRate, settings::Range{ kMinRainRate, kMaxRainRate } }.Help("How hard it rains in the weather's ordinary rain: 1 mm/h is drizzle, 25 mm/h heavy rain, 50 mm/h and up a downpour. The weather scales it by its rain density, and thunderstorms get bigger drops. Sets the drop sizes and how many drops fall. Weather overrides can give each weather its own rate."),
			settings::Field{ "WindSensitivity", "Wind Sensitivity", &Settings::WindSensitivity, settings::Range{ 0.25f, 4.0f } }.Help("How far the wind drives the rain sideways, gusts included. Higher slants the rain more in the same wind."),
			settings::Field{ "MotionStretch", "Motion Stretch", &Settings::MotionStretch, settings::Range{ 0.01f, 3.0f } }.Help("How long the exposure each drop streaks over is. Low values give round drops, higher values longer streaks."),
			settings::Field{ "MotionTransparency", "Motion Transparency", &Settings::MotionTransparency, settings::Range{ 0.0f, 1.0f } }.Help("Fades the drops; higher values make rain more transparent."),
			settings::Field{ "RainVisibility", "Rain Visibility", &Settings::RainVisibility, settings::Range{ 1.0f, 256.0f } }.Help("How visible each nearby drop is. 1 is physical: a drop covers so little of each pixel it crosses that it barely shows. Daylight needs more than night, since drops show far less against a lit backdrop: a night override can lower it."),
			settings::Field{ "RainVisibilityFactor", "Rain Visibility Factor", &Settings::RainVisibilityFactor, settings::Range{ 0.25f, 16.0f } }.Help("Multiplies Rain Visibility at every time of day, keeping the balance between day and night."),
			settings::Field{ "RainContrast", "Rain Contrast", &Settings::RainContrast, settings::Range{ 1.0f, 3.0f } }.Help("Each drop shows the ground through its middle and the sky around its edge. Higher pushes the two apart, so drops show against a flat sky as faint dark streaks. 1 is physical."),
			settings::Field{ "DropDensity", "Drop Density", &Settings::DropDensity, settings::Range{ 1, 16 } }.Help("How many volumes of nearby drops are drawn in heavy rain; lighter rain draws fewer. Each extra volume costs a little GPU time."),
			settings::Field{ "Gusts", "Enable Gusts", &Settings::Gusts }.Help("Gusts gather the rain into sheets: when one passes, the rain bursts heavier and is driven sideways, then eases into a lull before returning to normal. Storms gust hard, steady rain barely at all. Costs some GPU time."),
			settings::Field{ "WindGusts", "Gust Strength", &Settings::WindGusts, settings::Range{ 0.0f, 2.0f } }.Help("How strongly the gusts gather and drive the rain. The weather's wind scales it.") }
	};
}
