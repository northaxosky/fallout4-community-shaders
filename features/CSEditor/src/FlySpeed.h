#pragma once

#include "RE/B/BSInputEventUser.h"

#include <atomic>

namespace cs::features::cs_editor
{
	// The mouse wheel sets the free camera's speed while the player flies.
	class FlySpeed final : public RE::BSInputEventUser
	{
	public:
		// Main thread. Stop returns the speed that the game had.
		void Start();
		void Stop();
		float Get() const noexcept { return _speed.load(std::memory_order_relaxed); }

	private:
		bool ShouldHandleEvent(const RE::InputEvent* a_event) override;
		void OnButtonEvent(const RE::ButtonEvent* a_event) override;
		void Set(float a_speed);

		// The draw callback reads it. Zero until the first flight.
		std::atomic<float> _speed{ 0.0f };
		float _original = 0.0f;
	};
}
