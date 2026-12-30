#pragma once

#include "FlySpeed.h"
#include "Host/FeatureWindow.h"
#include "Host/WorldView.h"

#include <atomic>
#include <functional>

namespace cs::features::cs_editor
{
	// The CS Editor page over the running game, with a free camera.
	class EditorWindow
	{
	public:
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
			// The game has the input; the window stays visible.
			kFlying
		};

		void Toggle() noexcept;
		void Fly();
		void Update();

		std::atomic<State> _state{ State::kClosed };
		FlySpeed _speed;
		// Draw callback only.
		bool _drawing = false;
		// Main thread only.
		bool _wasFlying = false;
		bool _ownsCamera = false;
	};
}
