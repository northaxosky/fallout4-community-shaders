#pragma once

#include "Settings/SceneOverrides.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace cs::settings
{
	class LiveSettingsAccess;
}

namespace cs::scene
{
	struct Transitions
	{
		// Blend between two periods of the day.
		float periodHours = 1.0f;
		// Blend after walking into another exterior cell or region.
		float locationSeconds = 5.0f;
		float ease = 1.0f;
	};

	// Frame boundary or load time.
	void SetTransitions(const Transitions& a_transitions);

	// Linear at 0, a smootherstep at 1.
	float Ease(float a_linear, float a_ease);

	// The hour halfway through one of kPeriods.
	float GetPeriodMiddle(std::size_t a_period);
	// The one of kPeriods with the larger share at a_hour.
	std::size_t GetPeriodAt(float a_hour);

	// "Weather: Name, Day" for an entry of a layer.
	std::string DescribeEntry(Layer a_layer, std::string_view a_key);
	// Frame thread: what the scene lays over the settings now.
	const Resolved& GetResolved(const settings::LiveSettingsAccess& a_live);

	// Each frame, lays every feature's scene overrides over its settings.
	void InstallResolver();
}
