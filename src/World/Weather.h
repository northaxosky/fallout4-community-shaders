#pragma once

#include <span>

namespace RE
{
	class TESWeather;
}

namespace cs::engine
{
	struct WeatherSnapshot
	{
		const RE::TESWeather* current = nullptr;
		const RE::TESWeather* previous = nullptr;
		float transitionPct = 1.0f;
	};

	WeatherSnapshot SnapshotWeather() noexcept;

	// Rebuilds the list once game data is ready; call on the reading thread.
	void LoadWeatherList();
	// Every loaded weather, sorted by description.
	std::span<RE::TESWeather* const> GetAllWeathers();
}
