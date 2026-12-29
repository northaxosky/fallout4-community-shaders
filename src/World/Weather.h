#pragma once

#include <span>
#include <string>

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

	// "EditorID (form key)", or the key alone when the editor ID is unknown.
	std::string DescribeWeather(const RE::TESWeather* a_weather);

	// Rebuilds the list once game data is ready; call on the reading thread.
	void LoadWeatherList();
	// Every loaded weather, sorted by description.
	std::span<RE::TESWeather* const> GetAllWeathers();
}
