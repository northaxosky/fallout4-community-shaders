#pragma once

#include "RE/T/TESWeather.h"

#include <cstddef>
#include <cstdint>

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

	// FO4: base-game rain SPGDs use density 7; Skyrim's full rain is 3.
	inline constexpr float kFullRainDensity = 7.0f;

	// Drawn density of the weather's rain; 0 without rain.
	float RainDensity(const RE::TESWeather* a_weather) noexcept;
}
