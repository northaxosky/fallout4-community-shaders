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
			settings::Field{ "GustFrequency", "Gust frequency", &Settings::GustFrequency, settings::Range{ 0.25f, 4.0f } }.Help("How often gusts come. 1 = a chance of a gust about every 14 seconds; 2 = twice as often."),
			settings::Field{ "Shifts", "Wind shifts", &Settings::Shifts }.Help("In rain and dust storms the wind wanders, turns during some gusts and briefly drops. Calm and cloudy weather never shift. Grass, nearby trees and cables follow."),
			settings::Field{ "Turbulence", "Turbulence", &Settings::Turbulence, settings::Range{ 0.0f, 2.0f } }.Help("Constant wander of the wind direction and speed in storms. 1 = about 20 degrees either side in a dust storm. 0 = off."),
			settings::Field{ "TurnChance", "Turn chance", &Settings::TurnChance, settings::Range{ 0.0f, 2.0f } }.Help("How often a gust turns the wind. 1 = a quarter of rain gusts and half of dust storm gusts. 0 = no turns."),
			settings::Field{ "MaxAngle", "Max turn angle", &Settings::MaxAngle, settings::Range{ 0.0f, 150.0f } }.Help("The largest turn a gust makes, in degrees. Each turn is between about half this and this."),
			settings::Field{ "SnapMix", "Snap mix", &Settings::SnapMix, settings::Range{ 0.0f, 1.0f } }.Help("Share of turns that snap (about half a second) instead of ramping (a few seconds). 0 = always smooth, 1 = always snap."),
			settings::Field{ "Lulls", "Lulls", &Settings::Lulls, settings::Range{ 0.0f, 2.0f } }.Help("How often the storm wind briefly drops. 0 = no lulls."),
			settings::Field{ "Smoothing", "Foliage lag", &Settings::Smoothing, settings::Range{ 0.2f, 4.0f } }.Help("How many seconds grass and trees lag behind a shift."),
			settings::Field{ "WindStormBoost", "Storm sway boost", &Settings::WindStormBoost, settings::Range{ 0.0f, 2.0f } }.Help("Extra grass sway in a full storm. 1 = twice as strong. 0 = off."),
			settings::Field{ "WindGustStrength", "Gust strength", &Settings::WindGustStrength, settings::Range{ 0.0f, 2.0f } }.Help("How hard a gust pushes the grass over along the wind. Gusts are rarer and weaker in calm weather. 0 = no gusts."),
			settings::Field{ "WindFlutterStrength", "Flutter strength", &Settings::WindFlutterStrength, settings::Range{ 0.0f, 2.0f } }.Help("Fast shaking of the grass during gusts, strongest at a gust's peak. Rain adds 25%. 0 = off."),
			settings::Field{ "WindFlutterSpeed", "Flutter speed", &Settings::WindFlutterSpeed, settings::Range{ 2.0f, 15.0f } }.Help("How fast the grass shakes, in shakes per second."),
			settings::Field{ "WindStormRipple", "Storm ripple", &Settings::WindStormRipple, settings::Range{ 0.0f, 1.0f } }.Help("How much of the rolling ripple is left in a full storm. Lower = storms are mostly gusts and flutter. 1 = unchanged."),
			settings::Field{ "WindStormWaveSpeed", "Storm wave speed", &Settings::WindStormWaveSpeed, settings::Range{ 0.0f, 2.0f } }.Help("How much faster the grass waves move in a full storm. 0 = the game's speed, 1 = twice as fast."),
			settings::Field{ "WindStormWaveVariation", "Storm wave variation", &Settings::WindStormWaveVariation, settings::Range{ 0.0f, 1.0f } }.Help("How irregular storm waves are in length and height. 0 = steady."),
			settings::Field{ "WindGustFront", "Gust front", &Settings::WindGustFront }.Help("A gust sweeps across the land along the wind and reaches grass downwind later. Off = it reaches all grass at once."),
			settings::Field{ "WindFrontSpeed", "Front speed", &Settings::WindFrontSpeed, settings::Range{ 800.0f, 4000.0f } }.Help("How fast a gust front travels, in game units per second. Lower = a slower, more visible sweep.") }
	};
}
