#pragma once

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

	// Each frame, lays every feature's scene overrides over its settings.
	void InstallResolver();
}
