#pragma once

#include "FlySpeed.h"
#include "Host/FeatureWindow.h"
#include "Host/WorldView.h"
#include "TimePause.h"
#include "WeatherLock.h"

#include <atomic>
#include <functional>

namespace cs::features::cs_editor
{
	// The CS Editor page over the running game, with a free camera.
	class EditorWindow
	{
	public:
		EditorWindow(WeatherLock& a_weatherLock, const TimePause& a_timePause) noexcept :
			_weatherLock(a_weatherLock), _timePause(a_timePause) {}

		// Feature::Load only; false when the frame callback was refused.
		bool Install();
		// a_draw draws the page that the menu shows.
		host::FeatureWindow Describe(std::function<void()> a_draw);
		// The window's own buttons, at the top of the page.
		void DrawButtons();
		// Null while the menu page draws.
		std::optional<host::WorldView> GetWorldView() const;

		void Close() noexcept { _state.store(State::kClosed); }
		// Main thread, before a save or load; a save would keep the free camera.
		void LeaveCamera();

	private:
		enum class State : std::uint8_t
		{
			kClosed,
			kEditing,
			// The game has the input in both; the window stays visible.
			kFlying,
			kWalking
		};

		// In a loaded game with a living player. Main thread only.
		static bool CanBeOpen();
		static void DrawHistory();
		void Open() noexcept { _state.store(State::kEditing); }
		void Toggle();
		void Fly();
		void Walk();
		void Update();

		WeatherLock& _weatherLock;
		const TimePause& _timePause;
		std::atomic<State> _state{ State::kClosed };
		FlySpeed _speed;
		// Draw callback only.
		bool _drawing = false;
		// Main thread only.
		bool _wasOpen = false;
		bool _wasFlying = false;
		bool _ownsCamera = false;
	};
}
