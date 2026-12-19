#pragma once

#include "Settings/SettingsSchema.h"

struct DMUI_PointerState;

namespace cs::features::effects
{
	void SetPointer(const DMUI_PointerState& a_pointer);

	struct Settings
	{
		std::string preset;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "preset", "Preset folder", &Settings::preset } }
	};
}
