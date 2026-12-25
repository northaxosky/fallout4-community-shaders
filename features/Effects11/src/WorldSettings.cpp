#include "WorldSettings.h"

#include "EffectManager.h"
#include "SettingManager.h"

#include <algorithm>
#include <atomic>

namespace
{
	const auto neutral = std::make_shared<const WorldSettings>();
	std::atomic<std::shared_ptr<const WorldSettings>> published{ neutral };
}

std::shared_ptr<const WorldSettings> WorldSettings::Get()
{
	return published.load(std::memory_order_acquire);
}

void WorldSettings::Publish(uint32_t a_frame, bool a_enableEffect)
{
	auto& settingManager = SettingManager::GetSingleton();
	const auto& effectManager = EffectManager::GetSingleton();
	const auto& commonData = effectManager.GetCommonData();

	auto settings = std::make_shared<WorldSettings>();
	settings->frame = a_frame;
	settings->enableEffect = a_enableEffect;
	std::ranges::copy(commonData.timeOfDay1, settings->timeOfDay1);
	std::ranges::copy(commonData.timeOfDay2, settings->timeOfDay2);
	settings->currentWeatherID = effectManager.currentWeatherID;
	settings->previousWeatherID = effectManager.previousWeatherID;
	settings->weatherBlend = commonData.weather[2];

	settings->pointLighting.curve = settingManager.GetInterpolatedTimeOfDayValue("PointLightingCurve", "ENVIRONMENT");
	settings->pointLighting.desaturation = settingManager.GetInterpolatedTimeOfDayValue("PointLightingDesaturation", "ENVIRONMENT");
	settings->pointLighting.intensity = settingManager.GetInterpolatedTimeOfDayValue("PointLightingIntensity", "ENVIRONMENT");

	published.store(std::move(settings), std::memory_order_release);
}

void WorldSettings::Clear()
{
	published.store(neutral, std::memory_order_release);
}
