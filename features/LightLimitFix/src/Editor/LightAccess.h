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

	// Outlives the NiLight, which is new after each cell load.
	struct LightKey
	{
		RE::TESFormID form = 0;
		RE::TESFormID reference = 0;

		static LightKey Of(const RuntimeLightData& a_data) { return { a_data.formID, a_data.referenceID }; }
		bool operator==(const LightKey&) const = default;
	};

	// Session-only display state; nothing here is saved.
	struct LightView
	{
		std::vector<LightKey> off;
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
