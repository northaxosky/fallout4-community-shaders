#pragma once

#include "Settings/SceneOverrides.h"

#include <string>

namespace RE
{
	class TESWeather;
}

namespace cs::ui
{
	class EditSession;
}

namespace cs::features::cs_editor
{
	// Edits and persists each feature's overrides for one part of the scene.
	class SceneOverrideEditor
	{
	public:
		// a_transitionSeconds applies to a place without its own length.
		void Draw(const RE::TESWeather* a_weather, float a_transitionSeconds, ui::EditSession& a_edits);

	private:
		// Draws the pickers; the picked entry's key, empty for none.
		std::string DrawTarget(const RE::TESWeather* a_weather);
		std::string DrawLocationPicker();
		// Lists every other entry and copies the picked one to a_key.
		void DrawCopy(const std::string& a_key);

		scene::Layer _layer = scene::Layer::kWeather;
		// The layer to return to when the player leaves an interior.
		scene::Layer _outside = scene::Layer::kWeather;
		bool _interior = false;
		// Empty for an entry that holds all day.
		std::string _period;
		std::string _location;
	};
}
