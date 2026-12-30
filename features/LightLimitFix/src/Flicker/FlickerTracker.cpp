#include "FlickerTracker.h"

#include <cmath>

namespace cs::features::light_limit_fix
{
	void FlickerTracker::Note(const RE::NiLight& a_light, const RE::TESObjectLIGH& a_form, const RE::NiPoint3& a_offset)
	{
		using Flag = RE::OBJ_LIGH::Flag;
		const float amplitude = std::abs(a_form.data.flickerMovementAmplitude);
		// FO4: the only flags whose lights LIGH::Update moves.
		if (a_form.data.flags.any(Flag::kFlicker, Flag::kPulse, Flag::kPulseSlow) &&
			std::isfinite(amplitude) && amplitude > 0.0f)
			_moving[&a_light] = { amplitude, a_offset };
		else
			_moving.erase(&a_light);
	}

	std::optional<RE::NiPoint3> FlickerTracker::RestPosition(const RE::NiLight& a_light) const
	{
		constexpr float kFlickerReach = 1.5f;
		const auto it = _moving.find(&a_light);
		if (it == _moving.end() || !a_light.parent)
			return std::nullopt;
		// FO4: LIGH::Update offsets a flickering light from its parent's origin.
		const auto& parent = a_light.parent->world;
		const float reach = it->second.amplitude * kFlickerReach * parent.scale + 1.0f;
		const auto rest = parent * it->second.offset;
		const auto offset = rest - a_light.world.translate;
		if (offset.x * offset.x + offset.y * offset.y + offset.z * offset.z > reach * reach)
			return std::nullopt;
		return rest;
	}
}
