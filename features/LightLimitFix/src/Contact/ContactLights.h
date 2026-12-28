#pragma once

#include "LightData.h"

#include <RE/B/BSLight.h>
#include <RE/N/NiLight.h>
#include <RE/T/TESObjectLIGH.h>

#include <DirectXMath.h>

#include <array>
#include <span>
#include <unordered_map>
#include <vector>

namespace cs::features::light_limit_fix
{
	struct RuntimeLightData;

	// Pillars and walls would cast the contact shadows of larger lights.
	inline constexpr float kContactMaxLightRadius = 768.0f;

	struct ContactLight
	{
		DirectX::XMFLOAT3 position{};  // Relative to PosAdjust
		float radius = 0;              // At rest, without flicker
		float intensity = 0;           // Luminance at rest
		bool inView = false;
	};

	// The lights flagged LightFlags::kContactShadow.
	class ContactLights
	{
	public:
		void Begin(const DirectX::XMFLOAT4& a_posAdjust);
		// Skips lights whose contact shadows would be wrong.
		void Add(const RE::BSLight& a_light, const LightData& a_data, const RuntimeLightData* a_runtime);
		void End();
		void Clear();
		void NoteFlicker(const RE::NiLight& a_light, const RE::TESObjectLIGH& a_form);

		bool Contains(const RE::NiLight& a_light) const;
		std::span<const ContactLight> Lights() const noexcept { return _lights; }

	private:
		struct Tracked
		{
			float averageDimmer = 0;
			float flickerAmplitude = 0;
			bool seen = false;
			bool contact = false;
		};
		bool IsPlayerAttached(const RE::NiAVObject& a_object) const;

		std::unordered_map<const RE::NiLight*, Tracked> _tracked;
		std::vector<ContactLight> _lights;
		std::array<const RE::NiAVObject*, 2> _playerRoots{};
		DirectX::XMFLOAT4 _posAdjust{};
	};
}
