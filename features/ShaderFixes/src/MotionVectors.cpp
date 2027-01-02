#include "MotionVectors.h"

#include <atomic>
#include <cstdint>
#include <unordered_map>

#include "Log.h"
#include "Render/EngineCallSite.h"
#include "Render/FrameState.h"
#include "Render/LightingRenderPasses.h"
#include "Telemetry/Telemetry.h"

namespace cs::features::shader_fixes
{
	namespace
	{
		auto* L = cs::log::Get("cs.shaderfixes.motionvectors");

		using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;

		std::atomic_uint64_t g_corrections{ 0 };
		bool g_playerUpdateHooked = false;
		bool g_setSequencePositionHooked = false;

		void ResetPreviousWorldDownwards(RE::NiAVObject* a_object)
		{
			if (!a_object) {
				return;
			}
			if (auto* node = a_object->IsNode()) {
				for (auto& child : node->children) {
					ResetPreviousWorldDownwards(child.get());
				}
			}
			a_object->previousWorld = a_object->world;
		}

		void CacheWorldTransforms(
			RE::NiAVObject* a_object,
			std::unordered_map<RE::NiAVObject*, RE::NiTransform>& a_cache)
		{
			if (!a_object) {
				return;
			}
			if (auto* node = a_object->IsNode()) {
				for (auto& child : node->children) {
					CacheWorldTransforms(child.get(), a_cache);
				}
			}
			a_cache.try_emplace(a_object, a_object->world);
		}

		void RestorePreviousWorld(
			RE::NiAVObject* a_object,
			const std::unordered_map<RE::NiAVObject*, RE::NiTransform>& a_cache)
		{
			if (!a_object) {
				return;
			}
			if (auto* node = a_object->IsNode()) {
				for (auto& child : node->children) {
					RestorePreviousWorld(child.get(), a_cache);
				}
			}
			if (const auto it = a_cache.find(a_object); it != a_cache.end()) {
				a_object->previousWorld = it->second;
			}
		}

		struct TESObjectREFR_SetSequencePosition
		{
			static void thunk(RE::NiAVObject* a_object, RE::NiUpdateData* a_updateData)
			{
				func(a_object, a_updateData);
				ResetPreviousWorldDownwards(a_object);
				g_corrections.fetch_add(1, std::memory_order_relaxed);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct OnIdle_UpdatePlayer
		{
			static void thunk(RE::Main* a_main)
			{
				thread_local std::unordered_map<RE::NiAVObject*, RE::NiTransform> transforms;
				transforms.clear();

				auto* player = RE::PlayerCharacter::GetSingleton();
				CacheWorldTransforms(player ? player->Get3D(false) : nullptr, transforms);

				func(a_main);

				player = RE::PlayerCharacter::GetSingleton();
				RestorePreviousWorld(player ? player->Get3D(false) : nullptr, transforms);
				g_corrections.fetch_add(1, std::memory_order_relaxed);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		void CorrectPreviousWorld(const cs::engine::LightingRenderPassesCall& a_call) noexcept
		{
			const bool frozen = cs::render::GetFrameState().worldFrozen;
			const bool loading = cs::render::IsAnyMenuOpen({ cs::render::TrackedMenu::kLoading });
			const bool lod =
				a_call.property && a_call.property->flags.any(
									   ShaderFlag::kLODObjects,
									   ShaderFlag::kLODLandscape,
									   ShaderFlag::kLODLandBlend,
									   ShaderFlag::kMultiTextureLandscape);
			if (a_call.geometry && !loading &&
				(frozen || lod)) {
				a_call.geometry->previousWorld = a_call.geometry->world;
				g_corrections.fetch_add(1, std::memory_order_relaxed);
			}
		}
	}

	std::expected<void, std::string> InstallMotionVectors(Feature& a_owner)
	{
		if (!engine::RegisterPreLightingRenderPasses(a_owner, &CorrectPreviousWorld))
			return std::unexpected("Motion vector pass-list hook registration failed.");
		stl::detour_thunk<OnIdle_UpdatePlayer>(RE::ID::Main::OnIdle_UpdatePlayer);
		g_playerUpdateHooked = true;

		constexpr engine::CallSiteAnchor kSetSequencePositionUpdate{
			.name = "TESObjectREFR::SetSequencePosition -> NiAVObject::Update",
			.function = RE::ID::TESObjectREFR::SetSequencePosition,
			.offset = { 0x1D7, 0x1D7, 0x1D7 },
			.target = RE::ID::NiAVObject::Update
		};
		if (const auto site = engine::ResolveCallSite(kSetSequencePositionUpdate)) {
			stl::write_thunk_call<TESObjectREFR_SetSequencePosition>(*site);
			g_setSequencePositionHooked = true;
		} else {
			L->warn("Animated-object correction unavailable: {}", site.error());
		}
		L->info("Installed previous-transform corrections");
		return {};
	}

	void CollectMotionVectorTelemetry(telemetry::Sink& a_sink)
	{
		a_sink
			.Field("player_update_hook", g_playerUpdateHooked)
			.Field("set_sequence_position_hook", g_setSequencePositionHooked)
			.Field("loading_menu", render::IsAnyMenuOpen({ render::TrackedMenu::kLoading }))
			.Field("corrections", g_corrections.load(std::memory_order_relaxed));
	}
}
