#include "WeatherLock.h"

#include "Menu/Menu.h"
#include "World/EditorIDs.h"
#include "World/WeatherControl.h"

#include "RE/S/Sky.h"
#include "RE/T/TESWeather.h"

#include <format>
#include <utility>

namespace cs::features::cs_editor
{
	void WeatherLock::Update(bool a_open)
	{
		if (!engine::GetLockedWeather())
			_ownsLock = false;
		if (const bool wasOpen = std::exchange(_open, a_open); a_open != wasOpen) {
			_pending = a_open;
			if (!a_open)
				OnClosed();
		}
		if (_pending)
			LockForEditor();
	}

	void WeatherLock::LockForEditor()
	{
		auto* sky = RE::Sky::GetSingleton();
		// A lock ends a running fade at once, so the fade finishes first.
		if (!engine::GetLockedWeather()) {
			if (!sky || !sky->currentWeather || (sky->lastWeather && sky->currentWeatherPct < 1.0f))
				return;
			engine::LockWeather(sky->currentWeather);
			_ownsLock = true;
		}
		_pending = false;
	}

	void WeatherLock::OnClosed()
	{
		if (std::exchange(_ownsLock, false))
			engine::UnlockWeather();
		else if (const auto* locked = engine::GetLockedWeather())
			Menu::ShowToast(std::format("Weather is still locked: {}", engine::DescribeForm(locked)), 6.0f, dmui::Severity::kWarning, "CS Editor");
	}

	bool WeatherLock::IsPlayerLock() const
	{
		return !_ownsLock && engine::GetLockedWeather();
	}

	void WeatherLock::LockForPlayer(RE::TESWeather* a_weather)
	{
		if (!a_weather)
			return;
		engine::LockWeather(a_weather);
		_ownsLock = _pending = false;
	}

	void WeatherLock::ReleasePlayerLock()
	{
		if (_open && engine::GetLockedWeather())
			_ownsLock = true;
		else
			engine::UnlockWeather();
	}
}
