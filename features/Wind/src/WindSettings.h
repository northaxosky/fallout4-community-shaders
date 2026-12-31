#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::wind
{
	struct Settings
	{
		float GustFrequency = 1.0f;
		bool Shifts = true;
		float Turbulence = 1.0f;
		float TurnChance = 1.0f;
		float MaxAngle = 110.0f;
		float SnapMix = 0.3f;
		float Lulls = 1.0f;
		float Smoothing = 0.2f;

		float WindStormBoost = 1.0f;
		float WindGustStrength = 1.0f;
		float WindFlutterStrength = 0.2f;
		float WindFlutterSpeed = 2.5f;
		float WindStormRipple = 0.3f;
		float WindStormWaveSpeed = 1.0f;
		float WindStormWaveVariation = 0.5f;
		bool WindGustFront = true;
		float WindFrontSpeed = 1200.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "GustFrequency", "Gust frequency", &Settings::GustFrequency, settings::Range{ 0.25f, 4.0f } }.Help("How often gusts can come. 1 is up to one every 14 seconds, 2 is twice as often."),
			settings::Field{ "Shifts", "Wind shifts", &Settings::Shifts }.Help("In rain and dust storms, the wind changes direction and sometimes drops for a moment."),
			settings::Field{ "Turbulence", "Turbulence", &Settings::Turbulence, settings::Range{ 0.0f, 2.0f } }.Help("How far the wind wanders in storms. 1 is up to 20 degrees in dust storms and 10 in rain, 0 is off."),
			settings::Field{ "TurnChance", "Turn chance", &Settings::TurnChance, settings::Range{ 0.0f, 2.0f } }.Help("How often a gust turns the wind. 0 is never."),
			settings::Field{ "MaxAngle", "Max turn angle", &Settings::MaxAngle, settings::Range{ 0.0f, 150.0f } }.Help("The most a gust can turn the wind, in degrees."),
			settings::Field{ "SnapMix", "Snap mix", &Settings::SnapMix, settings::Range{ 0.0f, 1.0f } }.Help("How many turns are sudden. 0 makes all of them smooth, 1 makes all of them sudden."),
			settings::Field{ "Lulls", "Lulls", &Settings::Lulls, settings::Range{ 0.0f, 2.0f } }.Help("How often the wind drops for a moment in storms. 0 is never."),
			settings::Field{ "Smoothing", "Foliage lag", &Settings::Smoothing, settings::Range{ 0.2f, 4.0f } }.Help("Seconds until grass and trees follow a wind change."),
			settings::Field{ "WindStormBoost", "Storm sway boost", &Settings::WindStormBoost, settings::Range{ 0.0f, 2.0f } }.Help("How much more grass sways in a storm. 0 is off, 1 is twice as much."),
			settings::Field{ "WindGustStrength", "Gust strength", &Settings::WindGustStrength, settings::Range{ 0.0f, 2.0f } }.Help("How hard gusts push the grass over. 0 is off."),
			settings::Field{ "WindFlutterStrength", "Flutter strength", &Settings::WindFlutterStrength, settings::Range{ 0.0f, 2.0f } }.Help("How much grass shakes in gusts. 0 is off."),
			settings::Field{ "WindFlutterSpeed", "Flutter speed", &Settings::WindFlutterSpeed, settings::Range{ 2.0f, 15.0f } }.Help("Shakes per second."),
			settings::Field{ "WindStormRipple", "Storm ripple", &Settings::WindStormRipple, settings::Range{ 0.0f, 1.0f } }.Help("How much of the calm, rolling motion stays in a storm. Lower leaves mostly gusts."),
			settings::Field{ "WindStormWaveSpeed", "Storm wave speed", &Settings::WindStormWaveSpeed, settings::Range{ 0.0f, 2.0f } }.Help("How much faster grass moves in a storm. 0 is normal, 1 is twice as fast."),
			settings::Field{ "WindStormWaveVariation", "Storm wave variation", &Settings::WindStormWaveVariation, settings::Range{ 0.0f, 1.0f } }.Help("How uneven the waves in the grass are in a storm. 0 is even."),
			settings::Field{ "WindGustFront", "Gust front", &Settings::WindGustFront }.Help("Gusts travel across the land. Off hits all grass at once."),
			settings::Field{ "WindFrontSpeed", "Front speed", &Settings::WindFrontSpeed, settings::Range{ 800.0f, 4000.0f } }.Help("How fast gusts travel, in game units per second. Lower is easier to see.") }
	};
}
