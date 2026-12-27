#include "World/Weather.h"

#include "World/FormKey.h"

#include "RE/S/Sky.h"
#include "RE/T/TESDataHandler.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <string>
#include <vector>

namespace cs::engine
{
	WeatherSnapshot SnapshotWeather() noexcept
	{
		WeatherSnapshot s;
		auto* sky = RE::Sky::GetSingleton();
		if (!sky)
			return s;
		s.current = sky->currentWeather;
		s.previous = sky->lastWeather;
		s.transitionPct = std::clamp(sky->currentWeatherPct, 0.0f, 1.0f);
		return s;
	}

	namespace
	{
		std::vector<RE::TESWeather*>& WeatherList()
		{
			static std::vector<RE::TESWeather*> weathers;
			return weathers;
		}
	}

	void LoadWeatherList()
	{
		auto* dataHandler = RE::TESDataHandler::GetSingleton();
		if (!dataHandler)
			return;
		std::vector<std::pair<std::string, RE::TESWeather*>> sorted;
		for (auto* weather : dataHandler->GetFormArray<RE::TESWeather>()) {
			if (weather)
				sorted.emplace_back(DescribeForm(weather), weather);
		}
		std::ranges::sort(sorted, {}, &std::pair<std::string, RE::TESWeather*>::first);
		auto& weathers = WeatherList();
		weathers.clear();
		for (const auto& entry : sorted)
			weathers.push_back(entry.second);
	}

	std::span<RE::TESWeather* const> GetAllWeathers()
	{
		return WeatherList();
	}
}
