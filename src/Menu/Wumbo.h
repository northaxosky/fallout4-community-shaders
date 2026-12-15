#pragma once

#include <chrono>
#include <optional>

namespace cs::ui
{
	// Animation clock for the Wumbo toggle; the value itself lives with its owner.
	struct WumboState
	{
		using Clock = std::chrono::steady_clock;

		Clock::time_point epoch{ Clock::now() };
		// Empty until a click, so a loaded value draws settled with no burst.
		std::optional<Clock::time_point> changedAt;
	};

	// Rainbow-party checkbox; returns true when the user toggled it.
	[[nodiscard]] bool Wumbo(const char* a_label, bool& a_value, WumboState& a_state) noexcept;
}
