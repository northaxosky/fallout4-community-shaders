#include "WeatherTransition.h"

#include "Log.h"

#include "RE/S/Setting.h"
#include "RE/S/Sky.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cs::features::cs_editor::weather_transition
{
	namespace
	{
		auto* L = log::Get("cs.weather");

		// Bound a transition in game hours; each weather picks between them.
		constexpr std::array kDurationSettingNames{ "fWeatherTransMin", "fWeatherTransMax" };

		struct DurationSetting
		{
			RE::Setting* setting = nullptr;
			float baseline = 0.0f;
		};

		std::array<DurationSetting, kDurationSettingNames.size()> g_durations;
		bool g_baselineCaptured = false;
		float g_appliedScale = Settings{}.weatherTransitionScale;

		float g_lastRawPct = 1.0f;
		float g_lastEasedPct = 1.0f;
		bool g_accelerateRestored = false;

		// On first use, not at load: plugins may override the game settings.
		void CaptureDurationBaseline()
		{
			g_baselineCaptured = true;
			auto* collection = RE::GameSettingCollection::GetSingleton();
			for (std::size_t index = 0; index < kDurationSettingNames.size(); ++index) {
				auto* setting = collection ? collection->GetSetting(kDurationSettingNames[index]) : nullptr;
				if (!setting) {
					L->warn("{} is unavailable; the weather transition length cannot change it", kDurationSettingNames[index]);
					continue;
				}
				g_durations[index] = { setting, setting->GetFloat() };
			}
		}

		void SyncDurationScale(float a_scale)
		{
			if (a_scale == g_appliedScale)
				return;
			if (!g_baselineCaptured)
				CaptureDurationBaseline();
			g_appliedScale = a_scale;
			for (const auto& [setting, baseline] : g_durations)
				if (setting)
					setting->SetFloat(baseline * a_scale);
		}

		float Ease(float a_linear, float a_ease)
		{
			const float progress = std::clamp(a_linear, 0.0f, 1.0f);
			const float smoother = progress * progress * progress * (progress * (progress * 6.0f - 15.0f) + 10.0f);
			return std::lerp(progress, smoother, a_ease);
		}
	}

	void BeforeUpdate(RE::Sky& a_sky, const Settings& a_settings)
	{
		SyncDurationScale(a_settings.weatherTransitionScale);

		// Without a climate the engine keeps the old blend, so undo the easing.
		if (a_sky.currentWeatherPct == g_lastEasedPct)
			a_sky.currentWeatherPct = g_lastRawPct;

		// SetWeather snapshots the eased blend; the engine resumes it as linear.
		const bool accelerating = a_sky.flags.any(RE::Sky::Flags::kAccelerateWeather);
		if (accelerating && !g_accelerateRestored && a_sky.accelBeginPct == g_lastEasedPct)
			a_sky.accelBeginPct = g_lastRawPct;
		g_accelerateRestored = accelerating;
	}

	void AfterUpdate(RE::Sky& a_sky, const Settings& a_settings)
	{
		g_lastRawPct = a_sky.currentWeatherPct;
		g_lastEasedPct = Ease(g_lastRawPct, a_settings.transitionEase);
		a_sky.currentWeatherPct = g_lastEasedPct;
	}
}
