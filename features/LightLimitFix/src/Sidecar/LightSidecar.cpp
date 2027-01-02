#include "LightSidecar.h"

#include "Sidecar/InverseSquareMath.h"

#include <RE/N/NiUpdateData.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cs::features::light_limit_fix
{
	namespace
	{
		using Flag = RE::OBJ_LIGH::Flag;

		bool Same(const RE::NiColor& a_a, const RE::NiColor& a_b)
		{
			return a_a.r == a_b.r && a_a.g == a_b.g && a_a.b == a_b.b;
		}

		LightState ReadState(const RE::NiLight& a_light)
		{
			return { a_light.diff, a_light.dimmer, a_light.GetRadius(), a_light.local.translate };
		}

		static_assert(kAuthoredFlags[0].bit == std::to_underlying(Flag::kNegative) &&
					  kAuthoredFlags[1].bit == std::to_underlying(Flag::kFlicker) &&
					  kAuthoredFlags[2].bit == std::to_underlying(Flag::kPulse) &&
					  kAuthoredFlags[3].bit == std::to_underlying(Flag::kPulseSlow));

		LightState AuthoredState(const RuntimeLightData& a_data)
		{
			auto state = a_data.native;
			const auto& authored = a_data.authored;
			if (authored.color || authored.flags) {
				const auto channel = [&](std::size_t a_index, float a_native) {
					const float value = authored.color ? (*authored.color)[a_index] / 255.0f : std::abs(a_native);
					const bool negative = authored.flags ? (a_data.flags & kNegativeFlag) != 0 : std::signbit(a_native);
					return negative ? -value : value;
				};
				// FO4: a negative light holds its color negated.
				state.color = { channel(0, state.color.r), channel(1, state.color.g), channel(2, state.color.b) };
			}
			if (authored.fade)
				state.dimmer = a_data.created.fade > 0.0f ? state.dimmer * (*authored.fade / a_data.created.fade) : *authored.fade;
			// FO4: LIGH::Update moves a light around its parent's origin.
			state.position = a_data.RestPosition();
			if (a_data.IsAnimated())
				state.position += a_data.native.position;
			return state;
		}

		void ApplyNativeTerms(LightData& a_light, const RE::NiLight& a_source, float a_radius)
		{
			a_light.color = { a_source.diff.r, a_source.diff.g, a_source.diff.b };
			a_light.radius = a_radius;
			a_light.fade = a_source.dimmer;
			a_light.invRadius = 1.0f / a_radius;
		}

		void UpdateShaderData(RuntimeLightData& a_data, const RE::NiLight& a_light)
		{
			auto& light = a_data.shaderData;
			ApplyNativeTerms(light, a_light, a_data.authored.radius.value_or(a_data.native.radius));
			if ((light.lightFlags & static_cast<std::uint32_t>(LightFlags::kInverseSquare)) != 0) {
				light.fade *= 4 * a_data.intensityScale;
				// FO4: native Update animates only dimmer, so derived reach stays fixed.
				if (!a_data.derived)
					light.radius = CalculateRadius(light.fade, a_data.shadowCaster,
						a_data.cutoffOverride, a_data.size);
				light.invRadius = 1.0f / light.radius;
				light.fadeZone = 1.0f /
				                 (light.radius * std::clamp(kFadeZoneBase * light.invRadius, 0.0f, 1.0f));
				light.sizeBias = kScaledUnitsSq * a_data.size * a_data.size * 0.5f;
			}
		}
	}

	RE::NiPoint3 RuntimeLightData::RestPosition() const
	{
		auto position = rest;
		if (authored.offset)
			position += RE::NiPoint3((*authored.offset)[0], (*authored.offset)[1], (*authored.offset)[2]);
		return position;
	}

	LightData NativeLightData(const RE::NiLight& a_light, float a_radius)
	{
		LightData light{};
		ApplyNativeTerms(light, a_light, a_radius);
		light.lightFlags = static_cast<std::uint32_t>(LightFlags::kInitialised);
		return light;
	}

	const RuntimeLightData* LightSidecar::Find(const RE::NiLight& a_light) const
	{
		const auto entry = _lights.find(&a_light);
		return entry == _lights.end() ? nullptr : &entry->second.data;
	}

	const RuntimeLightData* LightSidecar::Refresh(const RE::NiLight& a_light,
		std::optional<bool> a_shadowCaster)
	{
		const auto it = _lights.find(&a_light);
		if (it == _lights.end())
			return nullptr;
		auto& data = it->second.data;
		if (a_shadowCaster)
			data.shadowCaster = *a_shadowCaster;
		UpdateShaderData(data, a_light);
		return &data;
	}

	bool LightSidecar::QueueUpdates(const RE::NiLight& a_light)
	{
		const auto it = _lights.find(&a_light);
		return it != _lights.end() && it->second.data.NeedsUpdates() && !std::exchange(it->second.data.updateQueued, true);
	}

	bool LightSidecar::UpdateCullRadius(const RE::NiLight& a_light)
	{
		const auto it = _lights.find(&a_light);
		if (it == _lights.end())
			return false;
		auto& data = it->second.data;
		const bool changed = data.cullRadius != data.shaderData.radius;
		data.cullRadius = data.shaderData.radius;
		return changed;
	}

	void LightSidecar::Entry::Observe()
	{
		const auto current = ReadState(*owner);
		auto& native = data.native;
		const auto& applied = data.applied;
		if (!Same(current.color, applied.color))
			native.color = current.color;
		if (current.radius != applied.radius)
			native.radius = current.radius;
		// A change is a flicker step from while the feature was off.
		if (data.SuppressesUpdates())
			return;
		if (current.dimmer != applied.dimmer)
			native.dimmer = current.dimmer;
		if (current.position != applied.position)
			(data.IsAnimated() ? native.position : data.rest) = current.position;
	}

	void LightSidecar::Entry::Write(const LightState& a_state)
	{
		auto& light = *owner;
		light.diff = a_state.color;
		light.dimmer = a_state.dimmer;
		if (light.local.translate != a_state.position) {
			light.local.translate = a_state.position;
			// As LIGH::Update moves a flickering light.
			RE::NiUpdateData update;
			update.SetFlag(RE::NiUpdateData::Flag::kSkipUpdateUpwardPass);
			light.Update(update);
		}
		data.applied = { a_state.color, a_state.dimmer, data.applied.radius, a_state.position };
	}

	void LightSidecar::Entry::SetRadius(float a_radius)
	{
		owner->SetRadius(a_radius);
		data.applied.radius = data.shaderData.radius = a_radius;
	}

	void LightSidecar::Entry::Restore()
	{
		Observe();
		auto state = data.native;
		if (!data.IsAnimated() || data.NeedsUpdates())
			state.position = data.rest;
		if (data.NeedsUpdates())
			state.dimmer = data.created.fade;
		Write(state);
		SetRadius(data.native.radius);
	}

	void LightSidecar::RestoreNative()
	{
		for (auto& [light, entry] : _lights) {
			(void)light;
			entry.Restore();
		}
	}

	void LightSidecar::RemoveReference(RE::TESFormID a_reference)
	{
		std::erase_if(_lights, [a_reference](auto& a_entry) {
			if (a_entry.second.data.referenceID != a_reference)
				return false;
			a_entry.second.Restore();
			return true;
		});
	}

	bool LightSidecar::Remove(const RE::NiLight& a_light)
	{
		const auto it = _lights.find(&a_light);
		if (it == _lights.end())
			return false;
		it->second.Restore();
		_lights.erase(it);
		return true;
	}

	RuntimeLightData& LightSidecar::Track(RE::NiLight& a_light, const RE::TESObjectLIGH& a_form,
		RE::TESFormID a_reference, float a_fade, bool a_shadowCaster)
	{
		const auto [it, added] = _lights.try_emplace(&a_light);
		auto& entry = it->second;
		auto& data = entry.data;
		if (added) {
			entry.owner = &a_light;
			data.native = data.applied = ReadState(a_light);
			data.flags = a_form.data.flags.underlying();
			// The engine reuses a light that may still hold its last flicker step.
			if (data.IsAnimated())
				data.native.dimmer = a_fade;
			else
				data.rest = data.native.position;
			data.native.position = {};
		} else {
			entry.Observe();
		}
		data.formID = a_form.GetFormID();
		data.referenceID = a_reference;
		data.formFlags = a_form.data.flags.underlying();
		data.shadowCaster = a_shadowCaster;
		data.cullRadius = data.native.radius;
		data.created = { .radius = data.native.radius,
			.fade = a_fade,
			.a = a_form.data.attenConstant,
			.b = a_form.data.attenScalar,
			.c = a_form.data.attenExponent };
		return data;
	}

	void LightSidecar::Author(RuntimeLightData& a_data, const AuthoredLight& a_authored,
		const std::optional<DerivedLight>& a_derived)
	{
		a_data.source = a_authored != AuthoredLight{} ? LightSource::kAuthored :
		                a_derived                     ? LightSource::kDerived :
		                                                LightSource::kNative;
		a_data.authored = a_authored;
		if (a_derived)
			a_data.authored.Apply(a_derived->authored);
		constexpr auto kMask = kNegativeFlag | kAnimatedFlags;
		const bool wasAnimated = a_data.IsAnimated();
		a_data.flags = a_authored.flags ? (a_data.formFlags & ~kMask) | *a_authored.flags : a_data.formFlags;
		// Drops the last flicker step.
		if (wasAnimated && !a_data.IsAnimated()) {
			a_data.native.dimmer = a_data.created.fade;
			a_data.native.position = {};
		}
		a_data.derived = a_derived.has_value();
		a_data.intensityScale = a_derived ? a_derived->intensityScale : 1.0f;
		const auto& authored = a_data.authored;
		a_data.cutoffOverride = std::clamp(authored.cutoff.value_or(1.0f), kMinCutoff, 1.0f);
		const float authoredSize = authored.size.value_or(kDefaultSize);
		a_data.size = std::clamp(authoredSize >= 50.0f ? kDefaultSize : authoredSize, 0.01f, 50.0f);
		auto& flags = a_data.shaderData.lightFlags;
		flags = authored.SetsFalloff() ? static_cast<std::uint32_t>(LightFlags::kInitialised) : 0;
		if (authored.inverseSquare.value_or(false))
			flags |= static_cast<std::uint32_t>(LightFlags::kInverseSquare);
		if (authored.linear.value_or(false))
			flags |= static_cast<std::uint32_t>(LightFlags::kLinear);
	}

	void LightSidecar::UpdateShadowBias(const RE::NiLight& a_light, float& a_bias, bool a_authored)
	{
		const auto it = _lights.find(&a_light);
		if (it == _lights.end())
			return;
		auto& data = it->second.data;
		if (!data.nativeShadowBias)
			data.nativeShadowBias = a_bias;
		a_bias = a_authored ? data.authored.shadowDepthBias.value_or(*data.nativeShadowBias) : *data.nativeShadowBias;
	}

	const RuntimeLightData* LightSidecar::Apply(const RE::NiLight& a_light, bool a_hidden, std::optional<bool> a_shadowCaster)
	{
		const auto it = _lights.find(&a_light);
		if (it == _lights.end())
			return nullptr;
		auto& entry = it->second;
		entry.Observe();
		auto state = AuthoredState(entry.data);
		if (a_hidden)
			state.dimmer = 0.0f;
		entry.Write(state);
		const auto* data = Refresh(a_light, a_shadowCaster);
		entry.SetRadius(data->shaderData.radius);
		return data;
	}
}
