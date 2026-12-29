#include "Render/FrameLimiter.h"

#include <Windows.h>

namespace cs::render
{
	namespace
	{
		std::int64_t Now() noexcept
		{
			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			return now.QuadPart;
		}
	}

	void FrameLimiter::Wait(std::uint32_t a_intervalUs) noexcept
	{
		if (!a_intervalUs) {
			_nextFrame = 0;
			_lastInterval = 0;
			return;
		}
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		const std::int64_t interval = a_intervalUs * frequency.QuadPart / 1'000'000;

		// Fixed cadence; a changed limit rebases the pending deadline.
		_nextFrame += interval - _lastInterval;
		_lastInterval = interval;

		const auto now = Now();
		if (now < _nextFrame)
			SleepUntil(_nextFrame, now, frequency.QuadPart);
		// Over an interval behind (hitch, limit just on): restart from now.
		_nextFrame = (now < _nextFrame + interval ? _nextFrame : now) + interval;
	}

	void FrameLimiter::SleepUntil(std::int64_t a_target, std::int64_t a_now, std::int64_t a_frequency) noexcept
	{
		if (!_timer)
			_timer.attach(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));

		// Timer wakes land late, more so on long waits, so spin the tail.
		const std::int64_t spin = a_frequency / 500 + (a_target - a_now) / 6;
		while (_timer) {
			LARGE_INTEGER due;
			due.QuadPart = -((a_target - a_now - spin) * 10'000'000 / a_frequency);
			if (due.QuadPart >= 0 || !SetWaitableTimerEx(_timer.get(), &due, 0, nullptr, nullptr, nullptr, 0))
				break;
			WaitForSingleObject(_timer.get(), 100);
			a_now = Now();
		}
		while (a_now < a_target) {
			YieldProcessor();
			a_now = Now();
		}
	}
}
