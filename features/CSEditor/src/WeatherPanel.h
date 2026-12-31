#pragma once

#include "TimePause.h"
#include "WeatherLock.h"

#include <chrono>
#include <cstdint>

namespace RE
{
	class Sky;
	class TESWeather;
}

namespace cs
{
	class Feature;
}

namespace cs::features::cs_editor
{
	// Upstream CSEditor's weather picker, status and information panels.
	class WeatherPanel
	{
	public:
		WeatherPanel(WeatherLock& a_lock, TimePause& a_time) noexcept : _lock(a_lock), _time(a_time) {}

		void DrawDevelopmentConditions();
		// The clock with its pause.
		void DrawGameTime();
		void DrawTimeSpeed();
		// The picker with its lock.
		void DrawWeather(RE::Sky& a_sky);
		void DrawStatus(RE::Sky& a_sky);
		void DrawControls(RE::Sky& a_sky);
		void DrawInformation(RE::Sky& a_sky);
		// One column, for the narrow on-screen window.
		void DrawCurrentInformation(const RE::Sky& a_sky);

		// The picked weather, else the current one; overrides edit this weather.
		RE::TESWeather* GetTargetWeather(const RE::Sky& a_sky) const;

	private:
		void DrawLock(RE::Sky& a_sky);
		void DrawPicker(const RE::Sky& a_sky);

		WeatherLock& _lock;
		TimePause& _time;
		std::uint32_t _flagFilter = 0x7F;
		bool _instantChange = true;
		RE::TESWeather* _selected = nullptr;
		RE::TESWeather* _cachedLastWeather = nullptr;
		float _timeScaleSlider = 20.0f;
		std::chrono::steady_clock::time_point _lastScrubRefresh;
	};
}
