#pragma once

#include "Sidecar/LightSidecar.h"

#include <vector>

namespace cs::features::light_limit_fix
{
	// A loaded light as the editor lists it.
	struct TrackedLight
	{
		// Names the light; it may be gone by the time the page draws.
		const RE::NiLight* light = nullptr;
		RuntimeLightData data;
		RE::NiPoint3 position;
	};

	// Session-only display state; nothing here is saved.
	struct LightView
	{
		const RE::NiLight* blinking = nullptr;
		bool hideRegular = false;
		bool hideInverseSquare = false;
	};

	std::vector<TrackedLight> GetTrackedLights();
	// The merged file values; a reference of 0 leaves the placed light out.
	AuthoredLight GetAuthoredLight(RE::TESFormID a_form, RE::TESFormID a_reference);
	// The blink ends by itself once this is no longer called each frame.
	void SetLightView(const LightView& a_view);
}
