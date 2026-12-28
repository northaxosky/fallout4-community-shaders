#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::cs_editor
{
	struct Settings
	{
		float weatherTransitionScale = 1.0f;
		float transitionEase = 1.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "weatherTransitionScale", "Weather Transition Length", &Settings::weatherTransitionScale, settings::Range{ 0.1f, 10.0f } }.Help("Multiplies how long every weather takes to blend into the next, keeping each weather's own pacing. A longer transition also delays a queued weather change, which waits for the running one to finish."),
			settings::Field{ "transitionEase", "Transition Easing", &Settings::transitionEase, settings::Range{ 0.0f, 1.0f } }.Help("Softens the start and end of weather transitions, sky included. 0 keeps a constant-speed blend.") }
	};
}
