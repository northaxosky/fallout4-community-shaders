#pragma once

#include "RE/T/TESWeather.h"

#include <cstdint>
#include <span>
#include <string>

namespace cs::engine
{
	struct WeatherSnapshot
	{
		const RE::TESWeather* current = nullptr;
		const RE::TESWeather* previous = nullptr;
		float transitionPct = 1.0f;
	};

	WeatherSnapshot SnapshotWeather() noexcept;

	// The engine stores these bytes as signed.
	[[nodiscard]] inline std::uint8_t GetWeatherByte(const RE::TESWeather& a_weather, RE::TESWeather::WeatherData a_data) noexcept
	{
		return static_cast<std::uint8_t>(a_weather.weatherData[static_cast<std::size_t>(a_data)]);
	}

	// "EditorID (form key)", or the key alone when the editor ID is unknown.
	std::string DescribeWeather(const RE::TESWeather* a_weather);

	// Rebuilds the list once game data is ready; call on the reading thread.
	void LoadWeatherList();
	// Every loaded weather, sorted by description.
	std::span<RE::TESWeather* const> GetAllWeathers();
}
