#pragma once

#include "Settings/SceneOverrides.h"

#include <set>
#include <string>

namespace RE
{
	class TESWeather;
}

namespace cs::features::cs_editor
{
	// Edits and persists each feature's overrides for one part of the scene.
	class SceneOverrideEditor
	{
	public:
		void Draw(const RE::TESWeather* a_weather);

	private:
		// Draws the pickers; the picked entry's key, empty for none.
		std::string DrawTarget(const RE::TESWeather* a_weather);
		std::string DrawLocationPicker();

		scene::Layer _layer = scene::Layer::kWeather;
		// Empty for an entry that holds all day.
		std::string _period;
		std::string _location;
		std::string _error;
		// Features with live overrides not yet written to the TOML.
		std::set<std::string, std::less<>> _unsaved;
	};
}
