#pragma once

#include "Settings/SettingsSchema.h"

struct DMUI_PointerState;

namespace cs::features::effects
{
	void SetPointer(const DMUI_PointerState& a_pointer);

	// FO4: the Legacy preset's id is the empty string, which a stored setting cannot tell from no choice, so Legacy is stored under a name no folder can have.
	inline constexpr std::string_view kLegacyPreset = "<Legacy>";

	struct Settings
	{
		std::string preset;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "preset", "Preset folder", &Settings::preset } }
	};
}
