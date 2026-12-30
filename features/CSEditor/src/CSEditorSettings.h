#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::cs_editor
{
	struct Settings
	{
		float weatherTransitionScale = 1.0f;
		float transitionEase = 1.0f;
		float periodTransitionHours = 1.0f;
		float locationTransitionSeconds = 5.0f;
		bool showWeatherWindow = false;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "weatherTransitionScale", "Weather Transition Length", &Settings::weatherTransitionScale, settings::Range{ 0.1f, 10.0f } }.Help("How long weathers take to blend."),
			settings::Field{ "transitionEase", "Transition Easing", &Settings::transitionEase, settings::Range{ 0.0f, 1.0f } }.Help("Softens the start and end of each blend."),
			settings::Field{ "periodTransitionHours", "Time of Day Transition Length", &Settings::periodTransitionHours, settings::Range{ 0.0f, 2.0f } }.Help("Game hours to blend into the next time of day."),
			settings::Field{ "locationTransitionSeconds", "Location Transition Length", &Settings::locationTransitionSeconds, settings::Range{ 0.0f, 300.0f } }.Help("Seconds to blend in a new place outdoors."),
			settings::Field{ "showWeatherWindow", "Weather Window", &Settings::showWeatherWindow }.Help("Keeps weather details on screen. Hotkey: Shift+F10 (default).") }
	};
}
