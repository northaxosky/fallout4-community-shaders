#pragma once

#include <cstdint>

#include <winrt/base.h>

namespace cs::render
{
	// Paces the main loop while no latency backend applies the limit.
	class FrameLimiter
	{
	public:
		// Main loop only. Waits out the interval; zero restarts the cadence.
		void Wait(std::uint32_t a_intervalUs) noexcept;

	private:
		void SleepUntil(std::int64_t a_target, std::int64_t a_now, std::int64_t a_frequency) noexcept;

		winrt::handle _timer;
		std::int64_t _nextFrame = 0;
		std::int64_t _lastInterval = 0;
	};
}
