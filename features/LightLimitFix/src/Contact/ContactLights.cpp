#include "ContactLights.h"

#include "Render/SharedData.h"
#include "Sidecar/InverseSquareMath.h"
#include "Sidecar/LightSidecar.h"

#include <RE/P/PlayerCharacter.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cs::features::light_limit_fix
{
	namespace
	{
		// Scale from the current dimmer to its running average.
		float RestScale(float& a_average, float a_dimmer)
		{
			constexpr float kSeconds = 2.0f;  // Well above a candle's flicker period
			// Far from the average the light was switched, not flickering.
			if (!(a_dimmer > 0.5f * a_average && a_dimmer < 2.0f * a_average))
				a_average = a_dimmer;
			else
				a_average += (a_dimmer - a_average) * std::clamp(render::GetRealTimeDelta() / kSeconds, 0.0f, 1.0f);
			return a_dimmer > 0.0f ? a_average / a_dimmer : 1.0f;
		}

		// FO4: LIGH::Update offsets a flickering light from its parent's origin.
		RE::NiPoint3 RestPosition(const RE::NiLight& a_light, float a_amplitude)
		{
			constexpr float kFlickerReach = 1.5f;
			const auto& position = a_light.world.translate;
			if (a_amplitude <= 0.0f || !a_light.parent)
				return position;
			const auto& parent = a_light.parent->world;
			const float reach = a_amplitude * kFlickerReach * parent.scale + 1.0f;
			const auto offset = parent.translate - position;
			const bool atRest = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z <= reach * reach;
			return atRest ? parent.translate : position;
		}
	}

	void ContactLights::Begin(const DirectX::XMFLOAT4& a_posAdjust)
	{
		_posAdjust = a_posAdjust;
		_lights.clear();
		const auto* player = RE::PlayerCharacter::GetSingleton();
		_playerRoots = { player ? player->Get3D(false) : nullptr, player ? player->Get3D(true) : nullptr };
		for (auto& [light, tracked] : _tracked)
			tracked.seen = tracked.contact = false;
	}

	void ContactLights::Add(const RE::BSLight& a_light, const LightData& a_data, const RuntimeLightData* a_runtime)
	{
		const auto* niLight = a_light.GetSourceLight();
		// FO4: the trace weighs no cone, and a negative weight breaks its pick.
		if (a_light.GetShape() == RE::BSLight::Shape::kCone ||
			a_data.color.x < 0.0f || a_data.color.y < 0.0f || a_data.color.z < 0.0f)
			return;
		// A carried light would shadow everything with the player's body.
		if (IsPlayerAttached(*niLight))
			return;

		auto& tracked = _tracked[niLight];
		tracked.seen = true;
		// Flicker in intensity or radius would shuffle the rays.
		const float restScale = RestScale(tracked.averageDimmer, niLight->dimmer);
		float radius = a_data.radius;
		if (a_runtime && !a_runtime->derived &&
			(a_data.lightFlags & static_cast<std::uint32_t>(LightFlags::kInverseSquare)) != 0)
			radius = CalculateRadius(a_runtime->shaderData.fade * restScale, a_runtime->shadowCaster,
				a_runtime->cutoffOverride, a_runtime->size);
		if (radius >= kContactMaxLightRadius)
			return;

		tracked.contact = true;
		const auto position = RestPosition(*niLight, tracked.flickerAmplitude);
		_lights.push_back({ .position = { position.x - _posAdjust.x, position.y - _posAdjust.y, position.z - _posAdjust.z },
			.radius = radius,
			.intensity = (a_data.color.x * 0.2126f + a_data.color.y * 0.7152f + a_data.color.z * 0.0722f) * a_data.fade * restScale,
			.inView = a_light.cullResult != 255 });
	}

	void ContactLights::End()
	{
		std::erase_if(_tracked, [](const auto& a_entry) { return !a_entry.second.seen; });
	}

	void ContactLights::Clear()
	{
		_tracked.clear();
		_lights.clear();
	}

	void ContactLights::NoteFlicker(const RE::NiLight& a_light, const RE::TESObjectLIGH& a_form)
	{
		using Flag = RE::OBJ_LIGH::Flag;
		// FO4: the only flags whose lights LIGH::Update moves.
		if (a_form.data.flags.any(Flag::kFlicker, Flag::kPulse, Flag::kPulseSlow))
			_tracked[&a_light].flickerAmplitude = std::abs(a_form.data.flickerMovementAmplitude);
	}

	bool ContactLights::Contains(const RE::NiLight& a_light) const
	{
		const auto it = _tracked.find(&a_light);
		return it != _tracked.end() && it->second.contact;
	}

	bool ContactLights::IsPlayerAttached(const RE::NiAVObject& a_object) const
	{
		for (const RE::NiAVObject* parent = a_object.parent; parent; parent = parent->parent) {
			if (parent == _playerRoots[0] || parent == _playerRoots[1])
				return true;
		}
		return false;
	}
}
