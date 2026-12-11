#pragma once

#include "Settings/SettingsSchema.h"

#include <tuple>

namespace cs::features::interior_sun
{
	struct Settings
	{
		bool ForceDoubleSidedRendering = true;
		float InteriorShadowDistance = 5000.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "ForceDoubleSidedRendering", "Force Double-Sided Rendering", &Settings::ForceDoubleSidedRendering }.Help("Disables backface culling during sun shadowmap rendering in interiors. Will prevent most light leaking through unmasked/unprepared interiors at a small performance cost."),
			settings::Field{ "InteriorShadowDistance", "Interior Shadow Distance", &Settings::InteriorShadowDistance, settings::Range{ 1000.0f, 8000.0f } }.Help("Sets the distance shadows are rendered at in interiors. Lower values provide higher quality shadows and improved performance but may cause distant interior spaces to light up incorrectly.") }
	};
}
