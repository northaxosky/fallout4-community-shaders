#include "ActorWetness.h"

#include <d3d11.h>

#include <algorithm>
#include <utility>

#include "RE/A/ACTOR_VALUE_MODIFIER.h"
#include "RE/A/Actor.h"
#include "RE/A/ActorValue.h"
#include "RE/P/PlayerCharacter.h"
#include "RE/P/ProcessLists.h"

namespace cs::features::skin
{
	namespace
	{
		constexpr std::uint32_t kCapacity = 65536;

		// FO4: action points stand in for stamina.
		float ActionPointShare(const RE::Actor& a_actor)
		{
			const auto* values = RE::ActorValue::GetSingleton();
			const auto* info = values ? values->actionPoints : nullptr;
			if (!info || a_actor.IsDead(true))
				return 1.0f;
			const float maximum = a_actor.GetPermanentActorValue(*info) + a_actor.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *info);
			// FO4: some creatures have no action points and never tire.
			return maximum > 0.0f ? a_actor.GetActorValue(*info) / std::max(maximum, 1.0f) : 1.0f;
		}

		float Sweat(const Settings& a_settings, float a_share)
		{
			// The two sliders are independent, so order them before building the ramp.
			const auto [full, start] = std::minmax({ a_settings.StartSweat, a_settings.FullSweat });
			const float range = start - full;
			return range < 1e-5f ? 0.0f : std::clamp((start - a_share) / range, 0.0f, 1.0f);
		}

		float4 Read(const Settings& a_settings, RE::Actor& a_actor)
		{
			const float height = a_actor.GetPositionZ();
			// FO4: the engine already resolves the water around a reference.
			const float submerged = std::max(a_actor.GetRelevantWaterHeight() - height, 0.0f);
			return { Sweat(a_settings, ActionPointShare(a_actor)), submerged > 0.0f ? 2.0f : 0.0f, height, submerged };
		}

		// Upstream's rule: wetness rises at once and fades; the water line only rises.
		float4 Fade(const float4& a_current, const float4& a_target, float a_step)
		{
			const auto fade = [a_step](float a_from, float a_to) { return a_from > a_to ? std::max(a_from - a_step, 0.0f) : a_to; };
			float4 next{ fade(a_current.x, a_target.x), fade(a_current.y, a_target.y), a_target.z, std::max(a_current.w, a_target.w) };
			if (next.y == 0.0f)
				next.w = 0.0f;
			return next;
		}

		bool IsWet(const float4& a_row) noexcept
		{
			return a_row.x > 0.0f || a_row.y > 0.0f;
		}
	}

	ActorWetness::ActorWetness() :
		_rows(1), _targets(1)
	{}

	void ActorWetness::Create()
	{
		_buffer = std::make_unique<buffer::StructuredBuffer>(buffer::StructuredBufferDesc<float4>(kCapacity, false), kCapacity);
		_buffer->CreateSRV();
		_buffer->SetName("Skin/ActorWetness");
	}

	std::uint16_t ActorWetness::Slot(std::uint32_t a_formID)
	{
		std::scoped_lock lock(_mutex);
		if (const auto known = _slots.find(a_formID); known != _slots.end())
			return known->second;
		if (_rows.size() == kCapacity)
			return 0;
		const auto slot = static_cast<std::uint16_t>(_rows.size());
		_slots.emplace(a_formID, slot);
		_rows.emplace_back();
		_targets.emplace_back();
		_dirty = true;
		_slotsUsed.store(slot, std::memory_order_relaxed);
		return slot;
	}

	void ActorWetness::Update(const Settings& a_settings, float a_delta)
	{
		_readings.clear();
		const auto read = [&](RE::Actor* a_actor) {
			if (a_actor && a_actor->Is3DLoaded())
				_readings.push_back({ a_actor->GetFormID(), Read(a_settings, *a_actor) });
			return RE::BSContainer::ForEachResult::kContinue;
		};
		if (auto* lists = RE::ProcessLists::GetSingleton())
			lists->ForEachHighActor(read);
		read(RE::PlayerCharacter::GetSingleton());

		const float step = a_delta / std::max(a_settings.WetFadeTime, 0.001f);
		std::scoped_lock lock(_mutex);
		for (std::size_t slot = 1; slot < _rows.size(); ++slot)
			_targets[slot] = { 0.0f, 0.0f, _rows[slot].z, 0.0f };
		for (const auto& [formID, wetness] : _readings) {
			if (const auto known = _slots.find(formID); known != _slots.end())
				_targets[known->second] = wetness;
		}
		std::uint32_t wet = 0;
		for (std::size_t slot = 1; slot < _rows.size(); ++slot) {
			// The shader skips the heights of a dry row, so they need no upload.
			auto next = Fade(_rows[slot], _targets[slot], step);
			next = IsWet(next) ? next : float4{};
			wet += IsWet(next) ? 1u : 0u;
			_dirty |= next != _rows[slot];
			_rows[slot] = next;
		}
		_wetActors.store(wet, std::memory_order_relaxed);
	}

	void ActorWetness::Reset()
	{
		std::scoped_lock lock(_mutex);
		std::ranges::fill(_rows, float4{});
		_dirty = true;
		_wetActors.store(0, std::memory_order_relaxed);
	}

	void ActorWetness::Upload(ID3D11DeviceContext* a_context)
	{
		if (!_buffer || !a_context)
			return;
		std::scoped_lock lock(_mutex);
		if (!std::exchange(_dirty, false))
			return;
		const D3D11_BOX used{ .left = 0, .top = 0, .front = 0, .right = static_cast<UINT>(_rows.size() * sizeof(float4)), .bottom = 1, .back = 1 };
		a_context->UpdateSubresource(_buffer->Resource(), 0, &used, _rows.data(), 0, 0);
	}
}
