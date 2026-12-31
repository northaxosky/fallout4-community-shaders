#pragma once

namespace RE
{
	class TESWeather;
}

namespace cs::features::cs_editor
{
	// Holds the weather while the editor is open; the player's lock stays.
	class WeatherLock
	{
	public:
		// Every frame, with whether the window is open.
		void Update(bool a_open);

		bool IsPlayerLock() const;
		void LockForPlayer(RE::TESWeather* a_weather);
		// The open editor keeps the weather locked.
		void ReleasePlayerLock();

	private:
		void LockForEditor();
		void OnClosed();

		bool _open = false;
		bool _pending = false;
		bool _ownsLock = false;
	};
}
