#pragma once

#include "Settings/SettingsSchema.h"

#include <array>
#include <string_view>
#include <tuple>

namespace cs::features::interior_sun
{
	struct Settings
	{
		bool ForceDoubleSidedRendering = true;
		float InteriorShadowDistance = 5000.0f;
		float GlobalDirectionalIntensity = 1.0f;
		float InteriorDirectionalIntensity = 1.0f;
		float ambientMult = 1.0f;
		float pointLightMult = 1.0f;
		bool sunlight_shadows = false;
	};

	inline constexpr settings::Range kIntensity{ 0.0f, 5.0f };
	inline constexpr settings::Range kMultiplier{ 0.0f, 10.0f };

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "ForceDoubleSidedRendering", "Force Double-Sided Rendering", &Settings::ForceDoubleSidedRendering }.Help("Disables backface culling during sun shadowmap rendering in interiors. Will prevent most light leaking through unmasked/unprepared interiors at a small performance cost."),
			settings::Field{ "InteriorShadowDistance", "Interior Shadow Distance", &Settings::InteriorShadowDistance, settings::Range{ 1000.0f, 8000.0f } }.Help("Sets the distance shadows are rendered at in interiors. Lower values provide higher quality shadows and improved performance but may cause distant interior spaces to light up incorrectly."),
			settings::Field{ "GlobalDirectionalIntensity", "Global Directional Light", &Settings::GlobalDirectionalIntensity, kIntensity }.Help("Scales sunlight in every sunlit interior."),
			settings::Field{ "InteriorDirectionalIntensity", "Directional Light", &Settings::InteriorDirectionalIntensity, kIntensity }.Help("Multiplies Global Directional Light. Override it per interior in the CS Editor to tune sunlight in one room."),
			settings::Field{ "ambientMult", "Ambient Multiplier", &Settings::ambientMult, kMultiplier }.Help("Scales the general room light in sunlit interiors."),
			settings::Field{ "pointLightMult", "Point Light Multiplier", &Settings::pointLightMult, kMultiplier }.Help("Scales lamps in sunlit interiors. Lights carried by characters keep their strength.") }
	};

	// FO4: no vanilla interior sets the sunlight flag, so a room override can.
	inline constexpr settings::Schema kCellSchema{
		std::tuple_cat(
			kSchema.fields,
			std::tuple{ settings::Field{ "sunlight_shadows", "Sunlight Shadows", &Settings::sunlight_shadows }.Help("Lets the sun and sky light this interior. Takes effect the next time the interior loads.") })
	};

	inline constexpr std::array<std::string_view, 5> kCellVariables{
		"sunlight_shadows", "InteriorShadowDistance", "InteriorDirectionalIntensity", "ambientMult", "pointLightMult"
	};

	// Rooms tuned by hand, in the `[features.InteriorSun.cell]` format.
	inline constexpr std::string_view kShippedCells = R"(
# TiconderogaStation01
"0x7D513~Fallout4.esm" = { __enabled = true, sunlight_shadows = true, InteriorDirectionalIntensity = 5.0, ambientMult = 0.4, pointLightMult = 0.25 }
)";
}
