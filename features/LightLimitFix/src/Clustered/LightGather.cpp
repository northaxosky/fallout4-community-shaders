#include "LightGather.h"

#include "Sidecar/LightSidecar.h"

#include <cmath>
#include <mutex>

namespace cs::features::light_limit_fix
{
	namespace
	{
		constexpr auto kInitialised = static_cast<std::uint32_t>(LightFlags::kInitialised);
		constexpr auto kShadowCaster = static_cast<std::uint32_t>(LightFlags::kShadowCaster);
		constexpr auto kNoWater = static_cast<std::uint32_t>(LightFlags::kNoWater);
	}

	LightData GetEffectLight(RE::BSLight& a_light, const RE::NiLight& a_source, SidecarSnapshot a_snapshot)
	{
		LightData light = a_snapshot(&a_light, true);
		if ((light.lightFlags & kInitialised) == 0) {
			light = NativeLightData(a_source, a_source.GetRadius());
			light.fade *= a_light.currentFade;
		}
		return light;
	}

	LightGather::LightGather()
	{
		_lights.reserve(kMaxLights);
		_cones.reserve(kMaxLights);
	}

	void LightGather::Clear()
	{
		_lights.clear();
		_cones.clear();
		_strict.Clear();
		_stats = {};
	}

	void LightGather::Gather(RE::ShadowSceneNode& a_scene, const DirectX::XMFLOAT4& a_posAdjust,
		SidecarSnapshot a_snapshot, LocalShadowResolver a_localShadow, ContactLightVisitor a_contact)
	{
		Clear();
		const auto add = [&](RE::BSLight* a_light, bool a_shadowList) {
			auto* niLight = a_light ? a_light->GetSourceLight() : nullptr;
			if (!niLight || niLight->GetAppCulled())
				return;

			LightData light = GetEffectLight(*a_light, *niLight, a_snapshot);
			const auto& position = niLight->world.translate;
			light.positionWS.data = { position.x - a_posAdjust.x, position.y - a_posAdjust.y, position.z - a_posAdjust.z };

			// FO4: kNegative lights carry negated color; upstream drops them.
			if ((std::abs(light.color.x) + std::abs(light.color.y) + std::abs(light.color.z)) * light.fade <= 1e-4f || light.radius <= 1e-4f)
				return;
			if (a_contact)
				a_contact(*a_light, light);
			// FO4: TestFrustumCull sets cullResult and fade for both lists.
			if (a_light->cullResult == 255)
				return;
			if (_lights.size() >= kMaxLights) {
				++_stats.dropped;
				return;
			}

			if (!a_light->affectWater)
				light.lightFlags |= kNoWater;
			if (a_shadowList) {
				light.lightFlags |= kShadowCaster;
				if (a_localShadow && a_light->IsShadowLight())
					a_localShadow(static_cast<RE::BSShadowLight&>(*a_light), light);
			}
			if (_strict.Mark(*a_light, light))
				++_stats.strictLights;

			ConeData cone;
			if (a_light->GetShape() == RE::BSLight::Shape::kCone) {
				// FO4: native upload adds 0.001 so exponent 0 stays "no cone".
				const auto& direction = niLight->world.rotate[0];
				cone = { .direction = { direction.x, direction.y, direction.z },
					.cosHalfAngle = a_light->cone.cosineCutoff,
					.exponent = a_light->cone.exponent + 0.001f };
				++_stats.coneLights;
			}
			_lights.push_back(light);
			_cones.push_back(cone);
			if (a_shadowList)
				++_stats.shadowLights;
		};

		std::scoped_lock lock(a_scene.lightLock);
		for (auto& light : a_scene.nonShadowLights)
			add(light.get(), false);
		for (auto& light : a_scene.shadowLights)
			add(light.get(), true);
		_stats.lights = static_cast<std::uint32_t>(_lights.size());
	}
}
