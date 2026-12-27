#include "RoomLighting.h"

#include "Render/Engine.h"
#include "Render/Occlusion/OccluderClassify.h"

#include "RE/B/BSLight.h"
#include "RE/B/BSShaderManager.h"
#include "RE/B/BSShadowLight.h"
#include "RE/I/ImageSpaceManager.h"
#include "RE/S/ShadowSceneNode.h"
#include "RE/T/TESObjectREFR.h"

#include <cmath>
#include <mutex>

namespace cs::features::interior_sun
{
	namespace
	{
		// Pip-Boy and muzzle lights hang off an actor and stay at full strength.
		bool IsCarried(const RE::NiLight& a_light)
		{
			const auto* owner = engine::OwnerOf(a_light);
			return owner && owner->GetFormType() == RE::ENUM_FORM_ID::kACHR;
		}
	}

	void RoomLighting::ScaledValue::Apply(float& a_value, float a_scale)
	{
		if (!_active || a_value != _written)
			_original = a_value;
		a_value = _written = _original * a_scale;
		_active = true;
	}

	void RoomLighting::Apply(const Scales& a_scales)
	{
		if (auto* imageSpace = RE::ImageSpaceManager::GetSingleton())
			_sun.Apply(imageSpace->currentEOFData.baseData.hdrData.sunlightScale, a_scales.sun);
		if (auto* state = RE::BSShaderManager::State::GetSingleton()) {
			auto& transform = state->GetDirectionalAmbientTransform();
			// The shader raises the transform's result to 2.2.
			const float scale = std::pow(a_scales.ambient, 1.0f / 2.2f);
			_ambient[0].Apply(transform.scale, scale);
			_ambient[1].Apply(transform.translate.x, scale);
			_ambient[2].Apply(transform.translate.y, scale);
			_ambient[3].Apply(transform.translate.z, scale);
		}
		ScaleLamps(a_scales.lamps);
	}

	void RoomLighting::RestoreLamps()
	{
		ScaleLamps(1.0f);
	}

	void RoomLighting::ScaleLamps(float a_scale)
	{
		const std::scoped_lock lampLock(_lampMutex);
		if (a_scale == 1.0f && _lamps.empty())
			return;
		if (auto* scene = engine::GetWorldShadowSceneNode()) {
			const std::scoped_lock lock(scene->lightLock);
			for (const auto* list : { &scene->nonShadowLights, &scene->shadowLights }) {
				for (const auto& entry : *list) {
					auto* light = entry ? entry->GetSourceLight() : nullptr;
					if (light && !IsCarried(*light))
						_lamps[light].Apply(light->dimmer, a_scale);
				}
			}
		}
		if (a_scale == 1.0f)
			_lamps.clear();
	}
}
