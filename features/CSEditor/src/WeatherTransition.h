#pragma once

#include "CSEditorSettings.h"

namespace RE
{
	class Sky;
}

// The engine rebuilds currentWeatherPct each frame; easing never feeds back.
namespace cs::features::cs_editor::weather_transition
{
	// Restores the raw blend the engine expects and applies a changed length.
	void BeforeUpdate(RE::Sky& a_sky, const Settings& a_settings);
	// Remembers the engine's raw blend and replaces it with the eased one.
	void AfterUpdate(RE::Sky& a_sky, const Settings& a_settings);
}
