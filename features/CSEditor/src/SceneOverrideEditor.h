#pragma once

#include "Settings/SceneOverrides.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace RE
{
	class TESWeather;
}

namespace cs
{
	class Feature;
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

		// Whether a time period was open for editing since the last call.
		bool TakePeriodEdited() noexcept { return std::exchange(_periodEdited, false); }

	private:
		// Draws the pickers; the picked entry's key, empty for none.
		std::string DrawTarget(const RE::TESWeather* a_weather);
		std::string DrawLocationPicker();
		// Picking a period moves the clock there; moving the clock picks its period.
		void DrawPeriodPicker(bool a_periodOnly);
		// Lists every other entry and copies the picked one to a_key.
		void DrawCopy(const std::string& a_key);
		// Clears a_key in every feature once the player confirms.
		void DrawClear(const std::string& a_key);
		// Saves a_key in each feature as one undo step; no table removes it.
		using Entries = std::vector<std::pair<Feature*, std::optional<toml::table>>>;
		void SaveEntries(const std::string& a_key, const Entries& a_entries) const;

		scene::Layer _layer = scene::Layer::kWeather;
		// The layer to return to when the player leaves an interior.
		scene::Layer _outside = scene::Layer::kWeather;
		bool _interior = false;
		// Empty for an entry that holds all day.
		std::string _period;
		// The clock when _period was last matched to it.
		float _periodHour = -1.0f;
		bool _periodEdited = false;
		std::string _location;
		// The entry whose clear waits for a confirmation.
		std::string _clearing;
	};
}
