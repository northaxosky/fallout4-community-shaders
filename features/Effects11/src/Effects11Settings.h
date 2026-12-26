#pragma once

#include "Settings/SettingsSchema.h"

#include <array>

struct DMUI_PointerState;

namespace cs::features::effects
{
	void SetPointer(const DMUI_PointerState& a_pointer);

	// FO4: the Legacy preset's id is the empty string, which a stored setting cannot tell from no choice, so Legacy is stored under a name no folder can have.
	inline constexpr std::string_view kLegacyPreset = "<Legacy>";

	enum class PassSelection
	{
		kAll,
		kPost,
		kScene
	};

	inline constexpr std::array kPasses{
		settings::Choice{ "All", PassSelection::kAll },
		settings::Choice{ "Post-processing only", PassSelection::kPost },
		settings::Choice{ "Scene only", PassSelection::kScene }
	};

	struct Settings
	{
		std::string preset;
		PassSelection passes = PassSelection::kAll;

		bool UsesScene() const noexcept { return passes != PassSelection::kPost; }
		bool UsesPost() const noexcept { return passes != PassSelection::kScene; }
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "preset", "Preset folder", &Settings::preset },
			settings::ChoiceField{ "render_passes", "Preset passes", &Settings::passes, kPasses }.Help("Use the whole preset, apply just its screen effects, or keep the game's image processing with the preset's scene lighting and materials.") }
	};
}
