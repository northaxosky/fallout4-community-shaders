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
			settings::Field{ "weatherTransitionScale", "Weather Transition Length", &Settings::weatherTransitionScale, settings::Range{ 0.1f, 10.0f } }.Help("Multiplies how long every weather takes to blend into the next, keeping each weather's own pacing. A longer transition also delays a queued weather change, which waits for the running one to finish."),
			settings::Field{ "transitionEase", "Transition Easing", &Settings::transitionEase, settings::Range{ 0.0f, 1.0f } }.Help("Softens the start and end of weather, time of day and location transitions, sky included. 0 keeps a constant-speed blend."),
			settings::Field{ "periodTransitionHours", "Time of Day Transition Length", &Settings::periodTransitionHours, settings::Range{ 0.0f, 2.0f } }.Help("Game hours that time of day overrides take to blend from one period into the next. Short periods shorten it."),
			settings::Field{ "locationTransitionSeconds", "Location Transition Length", &Settings::locationTransitionSeconds, settings::Range{ 0.0f, 300.0f } }.Help("Seconds that location overrides take to blend in after you walk into another exterior place. Loading screens switch at once."),
			settings::Field{ "showWeatherWindow", "Weather Window", &Settings::showWeatherWindow }.Help("Keeps the weather status and information on screen while you play. The weather window hotkey, Shift+F10 at first, switches this too.") }
	};
}
