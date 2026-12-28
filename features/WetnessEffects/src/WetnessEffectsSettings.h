#pragma once

#include "Settings/SettingsSchema.h"

#include <cstdint>

namespace cs::features::wetness_effects
{
	// Upstream's Nordic preset values, the defaults a fresh install applies.
	struct Settings
	{
		bool EnableWetnessEffects = true;
		float MaxRainWetness = 1.0f;
		float MaxPuddleWetness = 1.5f;
		float MaxShoreWetness = 1.0f;
		std::uint32_t ShoreRange = 32;
		float PuddleRadius = 1.0f;
		float PuddleMaxAngle = 0.95f;
		float PuddleMinWetness = 0.65f;  // FO4: 0.85 never forms a rain puddle.
		float MinRainWetness = 0.65f;
		float SkinWetness = 0.95f;

		bool EnableRaindropFx = true;
		bool EnableSplashes = true;
		bool EnableRipples = true;
		bool EnableVanillaRipples = false;
		float RaindropFxRange = 1000.0f;
		float RaindropGridSize = 3.0f;
		float RaindropInterval = 1.0f;
		float RaindropChance = 1.0f;
		float SplashesLifetime = 10.0f;
		float SplashesStrength = 1.05f;
		float SplashesMinRadius = 0.3f;
		float SplashesMaxRadius = 0.5f;
		float RippleStrength = 1.0f;
		float RippleRadius = 1.0f;
		float RippleBreadth = 0.5f;
		float RippleLifetime = 0.5f;

		bool EnableWallRain = true;
		float WallRainDensity = 1.0f;
		float WallRainDropSize = 1.0f;
		float WallRainTrailLength = 1.0f;
		float WallRainSpeed = 1.0f;
		float WallRainLayering = 1.0f;
		float WallRainNormalStrength = 2.0f;
		float WallRainWetness = 1.0f;
		float WallRainDarkening = 0.65f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "EnableWetnessEffects", "Enable Wetness", &Settings::EnableWetnessEffects }.Help("Enables a wetness effect near water and when it is raining."),
			settings::Field{ "MaxRainWetness", "Rain Wetness", &Settings::MaxRainWetness, settings::Range{ 0.0f, 2.5f } },
			settings::Field{ "MaxPuddleWetness", "Puddle Wetness", &Settings::MaxPuddleWetness, settings::Range{ 0.0f, 6.0f } },
			settings::Field{ "MaxShoreWetness", "Shore Wetness", &Settings::MaxShoreWetness, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "ShoreRange", "Shore Range", &Settings::ShoreRange, settings::Range{ 1u, 64u } }.Help("The maximum distance from a body of water that Shore Wetness affects."),
			settings::Field{ "PuddleRadius", "Puddle Radius", &Settings::PuddleRadius, settings::Range{ 0.3f, 3.0f } }.Help("The radius used to determine puddle size and location."),
			settings::Field{ "PuddleMaxAngle", "Puddle Max Angle", &Settings::PuddleMaxAngle, settings::Range{ 0.6f, 1.0f } }.Help("How flat a surface needs to be for puddles to form on it."),
			settings::Field{ "PuddleMinWetness", "Puddle Min Wetness", &Settings::PuddleMinWetness, settings::Range{ 0.0f, 1.0f } }.Help("The wetness value at which puddles start to form."),
			settings::Field{ "MinRainWetness", "Min Rain Wetness", &Settings::MinRainWetness, settings::Range{ 0.0f, 0.9f } }.Help("The minimum amount an object gets wet from rain."),
			settings::Field{ "SkinWetness", "Skin Wetness", &Settings::SkinWetness, settings::Range{ 0.0f, 1.0f } }.Help("How wet character skin and hair get during rain."),
			settings::Field{ "EnableRaindropFx", "Enable Raindrop Effects", &Settings::EnableRaindropFx },
			settings::Field{ "EnableSplashes", "Enable Splashes", &Settings::EnableSplashes }.Help("Enables small splashes of wetness on dry surfaces."),
			settings::Field{ "EnableRipples", "Enable Ripples", &Settings::EnableRipples }.Help("Enables circular ripples on puddles, and to a less extent other wet surfaces."),
			settings::Field{ "EnableVanillaRipples", "Enable Vanilla Ripples", &Settings::EnableVanillaRipples }.Help("Enables the game's own ripple meshes on water."),
			settings::Field{ "RaindropFxRange", "Effect Range", &Settings::RaindropFxRange, settings::Range{ 100.0f, 2000.0f } }.Help("Range for raindrop effects, in game units."),
			settings::Field{ "RaindropGridSize", "Grid Size", &Settings::RaindropGridSize, settings::Range{ 1.0f, 10.0f } }.Help("Spatial grid size for raindrop placement (smaller = more grid cells, higher GPU cost)."),
			settings::Field{ "RaindropInterval", "Interval", &Settings::RaindropInterval, settings::Range{ 0.1f, 2.0f } }.Help("How often raindrop effects are checked (lower = more frequent, moderate performance impact)."),
			settings::Field{ "RaindropChance", "Chance", &Settings::RaindropChance, settings::Range{ 0.0f, 1.0f } }.Help("Portion of raindrops that will actually cause splashes and ripples."),
			settings::Field{ "SplashesLifetime", "Splash Lifetime", &Settings::SplashesLifetime, settings::Range{ 0.1f, 20.0f } },
			settings::Field{ "SplashesStrength", "Splash Strength", &Settings::SplashesStrength, settings::Range{ 0.0f, 2.0f } },
			settings::Field{ "SplashesMinRadius", "Splash Min Radius", &Settings::SplashesMinRadius, settings::Range{ 0.0f, 1.0f } }.Help("As portion of grid size."),
			settings::Field{ "SplashesMaxRadius", "Splash Max Radius", &Settings::SplashesMaxRadius, settings::Range{ 0.0f, 1.0f } }.Help("As portion of grid size."),
			settings::Field{ "RippleStrength", "Ripple Strength", &Settings::RippleStrength, settings::Range{ 0.0f, 2.0f } },
			settings::Field{ "RippleRadius", "Ripple Radius", &Settings::RippleRadius, settings::Range{ 0.0f, 1.0f } }.Help("As portion of grid size."),
			settings::Field{ "RippleBreadth", "Ripple Breadth", &Settings::RippleBreadth, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "RippleLifetime", "Ripple Lifetime", &Settings::RippleLifetime, settings::Range{ 0.0f, 2.0f } }.Help("Seconds; capped at the raindrop interval."),
			settings::Field{ "EnableWallRain", "Enable Surface Rain Flow", &Settings::EnableWallRain }.Help("Raised water beads and narrow streams on exposed surfaces outside puddles. Uses Enable Raindrop Effects and Effect Range; excludes grass."),
			settings::Field{ "WallRainDensity", "Density", &Settings::WallRainDensity, settings::Range{ 0.0f, 3.0f } }.Help("Number of new drops and independent streams across the surface."),
			settings::Field{ "WallRainDropSize", "Drop Size", &Settings::WallRainDropSize, settings::Range{ 0.5f, 2.0f } }.Help("Overall drop size."),
			settings::Field{ "WallRainTrailLength", "Trail Length", &Settings::WallRainTrailLength, settings::Range{ 0.25f, 2.0f } }.Help("Length of the independent wet streaks and short drop trails."),
			settings::Field{ "WallRainSpeed", "Flow Speed", &Settings::WallRainSpeed, settings::Range{ 0.0f, 2.0f } }.Help("Downhill speed of released drops and stream heads. Zero stops sliding and stretching."),
			settings::Field{ "WallRainLayering", "Long Streaks", &Settings::WallRainLayering, settings::Range{ 0.0f, 2.0f } }.Help("Strength of independent narrow streams. Zero leaves only beads and their short trails."),
			settings::Field{ "WallRainNormalStrength", "Surface Relief", &Settings::WallRainNormalStrength, settings::Range{ 0.0f, 4.0f } }.Help("Curvature of rounded water drops and streak relief."),
			settings::Field{ "WallRainWetness", "Water Gloss", &Settings::WallRainWetness, settings::Range{ 0.0f, 2.0f } }.Help("Extra gloss on moving water and its narrow trails."),
			settings::Field{ "WallRainDarkening", "Trail Darkening", &Settings::WallRainDarkening, settings::Range{ 0.0f, 1.5f } }.Help("Darkening of short drop marks and long wet streaks.") }
	};
}
