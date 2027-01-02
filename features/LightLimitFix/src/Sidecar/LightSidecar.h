#pragma once

#include "Authoring/LightAuthoring.h"
#include "Authoring/LightDerivation.h"
#include "LightData.h"

#include <RE/N/NiLight.h>
#include <RE/N/NiPointer.h>
#include <RE/T/TESObjectLIGH.h>

#include <cstddef>
#include <unordered_map>

namespace cs::features::light_limit_fix
{
	enum class LightSource
	{
		kNative,
		kDerived,
		kAuthored
	};

	// The fields of a NiLight that authoring replaces.
	struct LightState
	{
		RE::NiColor color;
		float dimmer = 0;
		float radius = 0;
		RE::NiPoint3 position;
	};

	struct RuntimeLightData
	{
		LightData shaderData;
		RE::TESFormID formID = 0;
		RE::TESFormID referenceID = 0;
		LightSource source = LightSource::kNative;
		AuthoredLight authored;
		// The engine's own values as it created the light.
		NativeLight created;
		// The engine's latest values, and what we last wrote over them.
		LightState native, applied;
		// The form's flags, and those the light follows.
		std::uint32_t formFlags = 0, flags = 0;
		// Where the light sits when nothing animates it, before any offset.
		RE::NiPoint3 rest;
		// Set once the cell updates a light its form does not animate.
		bool updateQueued = false;
		float cutoffOverride = 1;
		float size = 0;
		float intensityScale = 1;
		bool shadowCaster = false;
		float cullRadius = 0;
		// The engine's own, known once a shadow light culls.
		std::optional<float> nativeShadowBias;
		bool derived = false;

		bool IsAnimated() const noexcept { return (flags & kAnimatedFlags) != 0; }
		bool NeedsUpdates() const noexcept { return IsAnimated() && (formFlags & kAnimatedFlags) == 0; }
		bool SuppressesUpdates() const noexcept { return !IsAnimated() && (formFlags & kAnimatedFlags) != 0; }
		// The authored rest position in the parent's space.
		RE::NiPoint3 RestPosition() const;
		bool HasFalloff() const noexcept { return shaderData.lightFlags != 0; }
	};

	LightData NativeLightData(const RE::NiLight& a_light, float a_radius);

	// FO4: a typed sidecar preserves native fields and owns identities through publication.
	class LightSidecar
	{
	public:
		const RuntimeLightData* Find(const RE::NiLight& a_light) const;
		const RuntimeLightData* Refresh(const RE::NiLight& a_light,
			std::optional<bool> a_shadowCaster = {});
		// True once for a light that nothing in its cell animates yet.
		bool QueueUpdates(const RE::NiLight& a_light);
		bool UpdateCullRadius(const RE::NiLight& a_light);
		// Puts the engine's own back while a_authored is false.
		void UpdateShadowBias(const RE::NiLight& a_light, float& a_bias, bool a_authored);
		void RestoreNative();
		void RemoveReference(RE::TESFormID a_reference);
		bool Remove(const RE::NiLight& a_light);

		// Records a light the engine just created, before anything writes to it.
		RuntimeLightData& Track(RE::NiLight& a_light, const RE::TESObjectLIGH& a_form,
			RE::TESFormID a_reference, float a_fade, bool a_shadowCaster);
		static void Author(RuntimeLightData& a_data, const AuthoredLight& a_authored,
			const std::optional<DerivedLight>& a_derived);
		// Writes the authored values over whatever the engine wrote last.
		const RuntimeLightData* Apply(const RE::NiLight& a_light, bool a_hidden, std::optional<bool> a_shadowCaster = {});

		template <class Visitor>
		void ForEach(Visitor&& a_visit)
		{
			for (auto& [light, entry] : _lights)
				a_visit(*entry.owner, entry.data);
		}

	private:
		struct Entry
		{
			RE::NiPointer<RE::NiLight> owner;
			RuntimeLightData data;
			// Takes over every field the engine changed since the last write.
			void Observe();
			// Everything but the radius, which may follow from the rest.
			void Write(const LightState& a_state);
			void SetRadius(float a_radius);
			void Restore();
		};
		std::unordered_map<const RE::NiLight*, Entry> _lights;
	};
}
