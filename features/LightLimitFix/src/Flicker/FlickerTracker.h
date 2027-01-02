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
		void Note(const RE::NiLight& a_light, const RE::TESObjectLIGH& a_form, const RE::NiPoint3& a_offset);
		void Remove(const RE::NiLight& a_light) { _moving.erase(&a_light); }
		void Clear() { _moving.clear(); }

		// Empty for a light that flicker does not move.
		std::optional<RE::NiPoint3> RestPosition(const RE::NiLight& a_light) const;

	private:
		struct Motion
		{
			float amplitude = 0;
			// Authored, from the parent's origin.
			RE::NiPoint3 offset;
		};
		std::unordered_map<const RE::NiLight*, Motion> _moving;
	};
}
