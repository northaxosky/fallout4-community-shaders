#include "InteriorSun.h"

#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Engine.h"
#include "Render/EngineCallSite.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderObservers.h"
#include "World/FormKey.h"
#include "World/Sky.h"

#include "RE/B/BSGraphics.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSShaderManager.h"
#include "RE/B/BSShaderProperty.h"
#include "RE/B/BSUtilityShader.h"
#include "RE/P/PlayerCharacter.h"
#include "RE/T/TES.h"
#include "RE/T/TESObjectCELL.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <utility>

namespace cs::features
{
	namespace
	{
		using CullMode = RE::BSGraphics::RasterStateCullMode;

		RE::BSGraphics::RasterStateTable g_savedRasterStates{};

		void SetupShadowCaster(RE::BSShader*, RE::BSRenderPass* a_pass) noexcept
		{
			InteriorSun::GetSingleton()->UpdateRasterStateCullMode(a_pass);
		}

		struct AIFormulas_GetInDetectionExterior
		{
			static bool thunk(RE::TESObjectREFR* a_ref)
			{
				return func(a_ref) || InteriorSun::GetSingleton()->IsPlayerInInteriorWithSun(a_ref);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The flags must be set before the engine reads them for sky mode and lights.
		struct LoadInterior
		{
			static void thunk(RE::TES* a_tes, RE::TESObjectCELL* a_cell, const RE::NiPoint3* a_position)
			{
				if (a_tes->interiorCell != a_cell)
					InteriorSun::GetSingleton()->OnInteriorChanging(a_cell);
				func(a_tes, a_cell, a_position);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct LeaveInterior
		{
			static void thunk(RE::TES* a_tes, const RE::NiPoint3* a_position)
			{
				InteriorSun::GetSingleton()->OnInteriorChanging(nullptr);
				func(a_tes, a_position);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		[[nodiscard]] bool InstallLightValuePatches(std::string& a_error)
		{
			constexpr engine::CallSiteAnchor kInDetectionExterior{
				.name = "AIProcess::CalculateLightValue -> AIFormulas::GetInDetectionExterior",
				.function = RE::ID::AIProcess::CalculateLightValue,
				.offset = { 0x160, 0x172, 0x172 },
				.target = RE::ID::AIFormulas::GetInDetectionExterior
			};
			static constexpr std::uint8_t kSunShortcutOG[]{ 0x75, 0x0F };
			static constexpr std::uint8_t kSunShortcut[]{ 0x75, 0x12 };
			// Stock interiors add the sun unoccluded; the raycast gates it.
			constexpr std::array kInteriorSunShortcut{
				engine::PatchSiteAnchor{ "AIProcess::CalculateLightValue interior sun branch", RE::ID::AIProcess::CalculateLightValue,
					{ 0x3B0, 0x5D7, 0x5D7 }, { { kSunShortcutOG, kSunShortcut, kSunShortcut } } }
			};
			constexpr std::uint8_t kNop[]{ 0x90, 0x90 };

			const auto site = engine::ResolveCallSite(kInDetectionExterior);
			if (!site) {
				a_error = site.error();
				return false;
			}
			if (const auto patched = engine::WritePatchGroup(kInteriorSunShortcut, kNop); !patched) {
				a_error = patched.error();
				return false;
			}
			stl::write_thunk_call<AIFormulas_GetInDetectionExterior>(*site);
			return true;
		}
	}

	InteriorSun* InteriorSun::GetSingleton()
	{
		static InteriorSun instance;
		return &instance;
	}

	bool InteriorSun::Configure(const toml::table& a_config, std::string& a_error)
	{
		return _live.Configure(a_config, a_error) && _cells.Configure(a_config.get("cell"), a_error);
	}

	void InteriorSun::Load()
	{
		// FO4: utility SetupGeometry stands in for RenderPassImmediately.
		engine::ObserveShaderGeometry(engine::ShaderInjectionTarget::kUtility, { &SetupShadowCaster, nullptr });

		// FO4: replays bake cull per record, so the raster table is swapped.
		using engine::ShadowLightKind;
		for (const auto kind : { ShadowLightKind::kDirectional, ShadowLightKind::kFrustum, ShadowLightKind::kParabolic }) {
			if (!engine::RegisterPreShadowLightRender(*this, kind, [this] { BeginShadowPass(); }) ||
				!engine::RegisterPostShadowLightRender(kind, [this] { EndShadowPass(); })) {
				FailLoad("Interior Sun shadow-pass hooks failed to register.");
				return;
			}
		}
		if (!engine::RegisterPreCommandBufferReplay(*this, [this] { BeginCommandBufferReplay(); }) ||
			!engine::RegisterPostCommandBufferReplay([this] { EndCommandBufferReplay(); })) {
			FailLoad("Interior Sun command-buffer hooks failed to register.");
			return;
		}

		if (std::string error; !InstallLightValuePatches(error)) {
			FailLoad("Interior Sun light-value patch failed: " + error);
			return;
		}
		stl::detour_thunk<LoadInterior>(RE::ID::TES::LoadInterior);
		stl::detour_thunk<LeaveInterior>(RE::ID::TES::LeaveInterior);
		Log()->info("Installed hooks");
	}

	void InteriorSun::Prepass()
	{
		const auto* tes = RE::TES::GetSingleton();
		const auto* cell = tes ? tes->interiorCell : nullptr;
		// Prepass also runs while disabled, so it restores the distance then.
		_interiorWithSun = IsEnabled() && cell && engine::InteriorRendersSunShadows(*cell);
		_cellSettings = _interiorWithSun ? _cells.Overlay(_settings, engine::FormKey(cell)) : _settings;
		SetShadowDistance(_interiorWithSun);
		_lighting.Apply(!_interiorWithSun ? interior_sun::RoomLighting::Scales{} :
											interior_sun::RoomLighting::Scales{
												.sun = _cellSettings.GlobalDirectionalIntensity * _cellSettings.InteriorDirectionalIntensity,
												.ambient = _cellSettings.ambientMult,
												.lamps = _cellSettings.pointLightMult });
	}

	void InteriorSun::OnInteriorChanging(RE::TESObjectCELL* a_next)
	{
		_lighting.RestoreLamps();
		if (a_next)
			SetSunlightFlags(*a_next);
	}

	void InteriorSun::SetSunlightFlags(RE::TESObjectCELL& a_cell)
	{
		using Flag = RE::TESObjectCELL::Flag;
		const auto stock = _stockCellFlags.find(a_cell.GetFormID());
		const bool lit = IsEnabled() && _cells.Overlay(_settings, engine::FormKey(&a_cell)).sunlight_shadows;
		if (lit && stock == _stockCellFlags.end()) {
			_stockCellFlags.emplace(a_cell.GetFormID(), static_cast<std::uint32_t>(a_cell.cellFlags.underlying()));
			a_cell.cellFlags.set(Flag::kShowSky, Flag::kUseSkyLighting, Flag::kSunlightShadows);
			// Distant LOD Only hands the room a fixed local sun.
			a_cell.cellFlags.reset(Flag::kDistantLODOnly);
		} else if (!lit && stock != _stockCellFlags.end()) {
			a_cell.cellFlags = static_cast<Flag>(stock->second);
			_stockCellFlags.erase(stock);
		}
	}

	// FO4: no interior distance setting; sun interiors swap the cached one.
	void InteriorSun::SetShadowDistance(bool a_interiorWithSun)
	{
		auto& distance = RE::BSShaderManager::GetCachedDirectionalShadowDistance();
		if (a_interiorWithSun) {
			if (!_engineShadowDistance)
				_engineShadowDistance = distance;
			distance = _cellSettings.InteriorShadowDistance;
		} else if (_engineShadowDistance) {
			distance = *std::exchange(_engineShadowDistance, std::nullopt);
		}
	}

	void InteriorSun::UpdateRasterStateCullMode(const RE::BSRenderPass* a_pass) const
	{
		if (!_doubleSidedShadowPass || !a_pass || !a_pass->shaderProperty)
			return;
		using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
		const auto flags = a_pass->shaderProperty->flags;
		// FO4: no kAssumeShadowmask flag; only skinned casters stay culled.
		const bool renderTwoSided = flags.all(Flag::kTwoSided) || flags.none(Flag::kSkinned);
		engine::SetRasterStateCullMode(renderTwoSided ? CullMode::kNone : CullMode::kBack);
	}

	void InteriorSun::BeginShadowPass()
	{
		_doubleSidedShadowPass = _interiorWithSun && _settings.ForceDoubleSidedRendering;
	}

	void InteriorSun::EndShadowPass()
	{
		if (std::exchange(_doubleSidedShadowPass, false))
			engine::SetRasterStateCullMode(CullMode::kBack);
	}

	// FO4: each replay runs one technique; skinned ones keep their culling.
	void InteriorSun::BeginCommandBufferReplay()
	{
		using Technique = RE::BSUtilityShader::Flags;
		const auto* shader = RE::BSUtilityShader::GetSingleton();
		if (!_doubleSidedShadowPass || !shader ||
			shader->GetRuntimeData().currentTechniqueID & std::to_underlying(Technique::kSkinned))
			return;
		auto& table = RE::BSGraphics::GetRasterStateTable();
		std::memcpy(g_savedRasterStates, table, sizeof(table));
		constexpr auto kNone = static_cast<std::size_t>(CullMode::kNone);
		constexpr auto kBack = static_cast<std::size_t>(CullMode::kBack);
		for (auto& fill : table)
			std::memcpy(fill[kBack], fill[kNone], sizeof(fill[kNone]));
		_rasterStatesSwapped = true;
		engine::MarkRasterStateDirty();
	}

	void InteriorSun::EndCommandBufferReplay()
	{
		if (!std::exchange(_rasterStatesSwapped, false))
			return;
		auto& table = RE::BSGraphics::GetRasterStateTable();
		std::memcpy(table, g_savedRasterStates, sizeof(table));
		engine::MarkRasterStateDirty();
	}

	bool InteriorSun::IsPlayerInInteriorWithSun(const RE::TESObjectREFR* a_ref) const
	{
		// FO4: only the player raycasts the sun; NPC light values stay stock.
		if (!IsEnabled() || !a_ref || a_ref != RE::PlayerCharacter::GetSingleton())
			return false;
		const auto* cell = a_ref->GetParentCell();
		return cell && engine::InteriorRendersSunShadows(*cell);
	}

	void InteriorSun::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		field(&Settings::ForceDoubleSidedRendering);
		field(&Settings::InteriorShadowDistance, { .format = "%.0f" });
		if (const ui::Section section{ "interior-sun-light-intensity", "Light Intensity" }; section) {
			field(&Settings::GlobalDirectionalIntensity, { .format = "%.2fx" });
			field(&Settings::InteriorDirectionalIntensity, { .format = "%.2fx" });
			field(&Settings::ambientMult, { .format = "%.2f" });
			field(&Settings::pointLightMult, { .format = "%.2f" });
		}
	}

	namespace
	{
		cs::AutoRegister<InteriorSun> _autoRegister;
	}
}
