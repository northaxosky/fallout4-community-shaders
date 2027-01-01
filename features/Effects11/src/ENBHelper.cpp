#include "ENBHelper.h"

// ENB Helper functionality
// Based on ENBHelperSE by aers (https://github.com/xSyphel/ENBHelperSE)
// Original code licensed under MIT License - Copyright (c) 2021 aers

namespace ENBHelper
{
	namespace
	{
		WeatherInfo cachedWeather;
		LocationInfo cachedLocation;
		TimeInfo cachedTime;

		int32_t GetClassification(RE::TESWeather* weather)
		{
			if (!weather)
				return -1;

			// FO4: the classification bits are the kFlags byte of TESWeather::weatherData.
			using Flags = RE::TESWeather::WeatherDataFlags;
			const auto flags = weather->weatherData[std::to_underlying(RE::TESWeather::WeatherData::kFlags)];

			if (flags & std::to_underlying(Flags::kPleasant))
				return 0;
			if (flags & std::to_underlying(Flags::kCloudy))
				return 1;
			if (flags & std::to_underlying(Flags::kRainy))
				return 2;
			if (flags & std::to_underlying(Flags::kSnow))
				return 3;

			return -1;
		}
	}

	void Update()
	{
		// FO4: F4CS caches no game singletons, so Sky, Calendar and the player come from CommonLibF4.
		if (const auto* sky = RE::Sky::GetSingleton()) {
			if (sky->currentWeather) {
				cachedWeather.currentWeatherFormID = sky->currentWeather->formID;
				cachedWeather.currentClassification = GetClassification(sky->currentWeather);
			} else {
				cachedWeather.currentWeatherFormID = 0;
				cachedWeather.currentClassification = -1;
			}

			if (sky->lastWeather) {
				cachedWeather.outgoingWeatherFormID = sky->lastWeather->formID;
				cachedWeather.outgoingClassification = GetClassification(sky->lastWeather);
			} else {
				cachedWeather.outgoingWeatherFormID = 0;
				cachedWeather.outgoingClassification = -1;
			}

			cachedWeather.weatherTransition = sky->currentWeatherPct;
			cachedTime.skyMode = sky->mode.underlying();
		} else {
			cachedWeather.currentWeatherFormID = 0;
			cachedWeather.currentClassification = -1;
			cachedWeather.outgoingWeatherFormID = 0;
			cachedWeather.outgoingClassification = -1;
			cachedWeather.weatherTransition = 0.0f;
			cachedTime.skyMode = 0;
		}

		// FO4: CommonLibF4's Calendar has no GetHour or GetDay, so the hour and day globals are read directly.
		if (const auto* calendar = RE::Calendar::GetSingleton(); calendar && calendar->gameHour && calendar->gameDay) {
			cachedTime.gameHour = calendar->gameHour->value;
			cachedTime.dayOfYear = calendar->gameDay->value + static_cast<float>(calendar->GetMonth()) * 30.0f;
		} else {
			cachedTime.gameHour = 12.0f;
			cachedTime.dayOfYear = 0.0f;
		}

		if (const auto* player = RE::PlayerCharacter::GetSingleton()) {
			// GetCurrentLocation() reads the parent cell without a null check and crashes before
			// the player is placed in the world (e.g. at the main menu), so guard on the cell.
			if (const auto* parentCell = player->GetParentCell()) {
				if (const auto* location = player->GetCurrentLocation()) {
					cachedLocation.locationFormID = location->formID;
				} else {
					cachedLocation.locationFormID = 0;
				}

				// FO4: CommonLibF4 names these IsInterior and GetWorldSpace.
				cachedLocation.isInterior = parentCell->IsInterior();
				if (!cachedLocation.isInterior) {
					if (const auto* worldSpace = player->GetWorldSpace()) {
						cachedLocation.worldSpaceFormID = worldSpace->formID;
					} else {
						cachedLocation.worldSpaceFormID = 0;
					}
				} else {
					cachedLocation.worldSpaceFormID = 0;
				}
			} else {
				cachedLocation.locationFormID = 0;
				cachedLocation.isInterior = false;
				cachedLocation.worldSpaceFormID = 0;
			}
		} else {
			cachedLocation.locationFormID = 0;
			cachedLocation.isInterior = false;
			cachedLocation.worldSpaceFormID = 0;
		}
	}

}
