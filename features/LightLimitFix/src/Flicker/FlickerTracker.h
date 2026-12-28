#pragma once

#include <RE/N/NiLight.h>
#include <RE/T/TESObjectLIGH.h>

#include <optional>
#include <unordered_map>

namespace cs::features::light_limit_fix
{
	// Finds the point a flickering light moves around.
	class FlickerTracker
	{
	public:
		void Note(const RE::NiLight& a_light, const RE::TESObjectLIGH& a_form);
		void Remove(const RE::NiLight& a_light) { _amplitudes.erase(&a_light); }
		void Clear() { _amplitudes.clear(); }

		// Empty for a light that flicker does not move.
		std::optional<RE::NiPoint3> RestPosition(const RE::NiLight& a_light) const;

	private:
		std::unordered_map<const RE::NiLight*, float> _amplitudes;
	};
}
