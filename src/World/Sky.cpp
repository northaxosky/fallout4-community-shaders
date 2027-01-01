#include "World/Sky.h"

#include "Render/Engine.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"

#include <algorithm>
#include <cmath>

#include "RE/B/BSGeometry.h"
#include "RE/B/BSLight.h"
#include "RE/B/BSShaderManager.h"
#include "RE/B/BSSkyShaderProperty.h"
#include "RE/D/DrawWorld.h"
#include "RE/I/ImageSpaceManager.h"
#include "RE/M/Main.h"
#include "RE/N/NiAVObject.h"
#include "RE/N/NiBillboardNode.h"
#include "RE/N/NiLight.h"
#include "RE/N/NiNode.h"
#include "RE/S/ShadowSceneNode.h"
#include "RE/S/Sky.h"
#include "RE/S/Sun.h"
#include "RE/T/TES.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWorldSpace.h"

namespace cs::engine
{
	namespace
	{
		// Cast because NiDirectionalLight is incomplete here.
		[[nodiscard]] const RE::NiLight* GetWeatherSun() noexcept
		{
			const auto* sky = RE::Sky::GetSingleton();
			return sky && sky->sun ? reinterpret_cast<const RE::NiLight*>(sky->sun->light.get()) : nullptr;
		}

		// DeferredLightsImpl's own test for its clipped local pass.
		[[nodiscard]] const RE::NiLight* GetRoomSun() noexcept
		{
			const auto* state = RE::BSShaderManager::State::GetSingleton();
			const auto* scene = GetWorldShadowSceneNode();
			if (!state || !state->GetClipVolumeGeometry() || !scene || !scene->localSunLight || HasSunShadows())
				return nullptr;
			return scene->localSunLight->GetSourceLight();
		}

		[[nodiscard]] const RE::NiLight* GetSceneSun() noexcept
		{
			const auto* room = GetRoomSun();
			return room ? room : GetWeatherSun();
		}

		bool TryGetDirectionWS(const RE::NiLight* a_light, float& outX, float& outY, float& outZ) noexcept
		{
			if (!a_light)
				return false;
			// World rotation row zero is the light's propagation direction.
			const auto& row = a_light->world.rotate.entry[0];
			const float invLen = 1.0f / std::max(std::sqrt(row.x * row.x + row.y * row.y + row.z * row.z), 1e-6f);
			outX = row.x * invLen;
			outY = row.y * invLen;
			outZ = row.z * invLen;
			return true;
		}
	}

	bool TryGetSunDirectionWS(float& outX, float& outY, float& outZ) noexcept
	{
		return TryGetDirectionWS(GetWeatherSun(), outX, outY, outZ);
	}

	bool TryGetSceneSunDirectionWS(float& outX, float& outY, float& outZ) noexcept
	{
		return TryGetDirectionWS(GetSceneSun(), outX, outY, outZ);
	}

	RE::BSSkyShaderProperty* GetSkyShaderProperty(RE::BSGeometry* a_geometry)
	{
		return a_geometry ? netimmerse_cast<RE::BSSkyShaderProperty*>(a_geometry->properties[1].get()) : nullptr;
	}

	const RE::BSSkyShaderProperty* GetSkyShaderProperty(const RE::BSGeometry* a_geometry)
	{
		return GetSkyShaderProperty(const_cast<RE::BSGeometry*>(a_geometry));
	}

	bool TryGetSunDiscDirectionWS(float& outX, float& outY, float& outZ) noexcept
	{
		const auto* sky = RE::Sky::GetSingleton();
		if (!sky || !sky->root || !sky->sun || !sky->sun->root)
			return false;
		// The sky root sits at the camera; the sun root's offset is the disc.
		const auto offset = sky->sun->root->world.translate - sky->root->world.translate;
		const float length = std::sqrt(offset.SqrLength());
		if (!(length > 0.0f) || !std::isfinite(length))
			return false;
		outX = offset.x / length;
		outY = offset.y / length;
		outZ = offset.z / length;
		return true;
	}

	namespace
	{
		[[nodiscard]] bool TryGetLinearSunColor(const RE::NiLight& a_light, const RE::NiColor& a_diffuse, float a_scale, DirectX::XMFLOAT3& a_color) noexcept
		{
			const float scale = a_light.dimmer * a_scale;
			const auto linear = [scale](float a_value) {
				return std::pow(std::max(a_value, 0.0f), kLightGamma) * scale;
			};
			a_color = { linear(a_diffuse.r), linear(a_diffuse.g), linear(a_diffuse.b) };
			return std::isfinite(a_color.x) && std::isfinite(a_color.y) && std::isfinite(a_color.z);
		}

		// BSDFLightShader::SetupGeometry: pow(diffuse, 2.2) * dimmer * HDR sunlight scale.
		[[nodiscard]] float GetSunlightScale() noexcept
		{
			const auto* imageSpace = RE::ImageSpaceManager::GetSingleton();
			return imageSpace ? imageSpace->currentEOFData.baseData.hdrData.sunlightScale : 1.0f;
		}
	}

	bool TryGetSunLightColor(const RE::NiColor& a_diffuse, DirectX::XMFLOAT3& a_color) noexcept
	{
		const auto* light = GetWeatherSun();
		return light && TryGetLinearSunColor(*light, a_diffuse, GetSunlightScale(), a_color);
	}

	bool TryGetSceneSunLightColor(DirectX::XMFLOAT3& a_color) noexcept
	{
		const auto* light = GetSceneSun();
		return light && TryGetLinearSunColor(*light, light->diff, GetSunlightScale(), a_color);
	}

	bool TryGetSceneAmbientRows(DirectX::XMFLOAT4 (&a_rows)[3]) noexcept
	{
		const auto* state = RE::BSShaderManager::State::GetSingleton();
		if (!state)
			return false;
		const auto& transform = GetRoomSun() ? state->GetLocalDirectionalAmbientTransform() : state->GetDirectionalAmbientTransform();
		// BSDFLightShader::SetupGeometry: (N, 1) * [scale * rotate; translate, 1].
		const auto& rotate = transform.rotate.entry;
		const float scale = transform.scale;
		const float translate[3]{ transform.translate.x, transform.translate.y, transform.translate.z };
		const auto column = [&](const RE::NiPoint4& a_row, std::size_t a_channel) {
			return (a_channel == 0 ? a_row.x : a_channel == 1 ? a_row.y :
																a_row.z) *
			       scale;
		};
		for (std::size_t channel = 0; channel < 3; ++channel) {
			a_rows[channel] = {
				column(rotate[0], channel),
				column(rotate[1], channel),
				column(rotate[2], channel),
				translate[channel]
			};
		}
		return std::isfinite(scale);
	}

	float SunDiscVisibility() noexcept
	{
		const auto* sky = RE::Sky::GetSingleton();
		const auto* sun = sky ? sky->sun : nullptr;
		if (!sun || !IsFullSky() || !sun->root || sun->root->GetAppCulled() || !sun->sunBaseNode || sun->sunBaseNode->GetAppCulled())
			return 0;
		const auto* property = GetSkyShaderProperty(sun->sunBase.get());
		return property ? std::clamp(property->kBlendColor.a, 0.f, 1.f) : 0.f;
	}

	SunGlare GetSunGlare() noexcept
	{
		// BSDFCompositeShader::SetupGeometry: sun color without the HDR scale.
		SunGlare glare{};
		const auto* sky = RE::Sky::GetSingleton();
		const auto* light = GetWeatherSun();
		if (!light || !IsFullSky() || !TryGetLinearSunColor(*light, light->diff, 1.0f, glare.color))
			return {};
		// Sun::Update stores the same fade in the disc property's blend alpha.
		const auto* property = GetSkyShaderProperty(sky->sun->sunBase.get());
		if (!property)
			return {};
		glare.intensity = property->kBlendColor.a;
		if (float x, y, z; TryGetSunDirectionWS(x, y, z))
			glare.direction = { -x, -y, -z };
		return glare;
	}

	void RefreshFrozenSky(bool a_parts)
	{
		render::PostToFrame([a_parts] {
			const auto* main = RE::Main::GetSingleton();
			auto* sky = RE::Sky::GetSingleton();
			// Main::OnIdle_UpdateSky returns on this test, then runs these steps.
			const bool skipped = main && ((main->inMenuMode && !main->inDialog) || main->freezeTime);
			if (!sky || render::GetFrameState().mainOrLoading)
				return;
			if (a_parts)
				sky->flags.set(RE::Sky::Flags::kWeatherForced);
			if (!skipped)
				return;
			sky->Update(0.0f);
			if (!RE::NVGodrays::IsEnabled())
				return;
			RE::NVGodrays::MediumSettings medium{};
			RE::NVGodrays::PostprocessSettings postprocess{};
			sky->GetGodraysSettings(&medium, &postprocess);
			RE::DrawWorld::SetGodraySettings(&medium, &postprocess);
		});
	}

	bool IsSkyHidden() noexcept
	{
		const auto* sky = RE::Sky::GetSingleton();
		return sky && sky->flags.all(RE::Sky::Flags::kHideSky);
	}

	bool IsFullSky() noexcept
	{
		const auto* sky = RE::Sky::GetSingleton();
		return sky && sky->mode.get() == RE::Sky::Mode::kFull;
	}

	namespace
	{
		[[nodiscard]] bool ExteriorWorldspaceHasSky(const RE::TES& a_tes) noexcept
		{
			return !a_tes.interiorCell && a_tes.worldSpace && !a_tes.worldSpace->flags.any(RE::TESWorldSpace::FLAG::kNoSky);
		}
	}

	bool IsInterior() noexcept
	{
		const auto* tes = RE::TES::GetSingleton();
		// FO4: kFixedDimensions marks open-sky worlds; Sky::mode replaces it.
		return !(tes && ExteriorWorldspaceHasSky(*tes) && IsFullSky());
	}

	bool IsSkylessInterior() noexcept
	{
		const auto* tes = RE::TES::GetSingleton();
		const auto* cell = tes ? tes->interiorCell : nullptr;
		if (!cell || !cell->IsInterior() || cell->cellFlags.any(RE::TESObjectCELL::Flag::kUseSkyLighting))
			return false;
		const auto* sky = RE::Sky::GetSingleton();
		return sky && (sky->mode.get() == RE::Sky::Mode::kInterior || sky->mode.get() == RE::Sky::Mode::kNone);
	}

	bool InteriorRendersSunShadows(const RE::TESObjectCELL& a_cell) noexcept
	{
		return a_cell.cellFlags.all(RE::TESObjectCELL::Flag::kUseSkyLighting, RE::TESObjectCELL::Flag::kSunlightShadows);
	}

	bool HasSunShadows() noexcept
	{
		const auto* tes = RE::TES::GetSingleton();
		if (!tes)
			return false;
		if (const auto* cell = tes->interiorCell)
			return InteriorRendersSunShadows(*cell);
		const auto* sky = RE::Sky::GetSingleton();
		return ExteriorWorldspaceHasSky(*tes) && sky && sky->mode.get() != RE::Sky::Mode::kNone;
	}
}
