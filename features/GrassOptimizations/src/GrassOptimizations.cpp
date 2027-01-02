#include "GrassOptimizations.h"

#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "RE/C/CreateGrassParams.h"
#include "RE/G/GrassParam.h"
#include "RE/M/Main.h"
#include "RE/T/TESDataHandler.h"
#include "RE/T/TESLoadGameEvent.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESObjectLAND.h"
#include "RE/T/TESWorldSpace.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/EngineCallSite.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameProfiler.h"
#include "Render/HookRegistry.h"
#include "Render/Occlusion/OccluderBatch.h"
#include "Render/Occlusion/OccluderScene.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Telemetry/Telemetry.h"

#include <cstring>

namespace cs::features
{
	namespace
	{
		using grass_optimizations::GroupDraw;

		struct DrawGrassGroup_Hook
		{
			static void thunk(RE::BSGraphics::Renderer* a_renderer, RE::BSGraphics::TriShape* a_mesh, std::uint32_t a_startIndex,
				std::uint32_t a_triangles, std::uint32_t a_instances, std::uint64_t a_vertexDesc, RE::BSGraphics::VertexBuffer* a_stream)
			{
				auto* feature = GrassOptimizations::GetSingleton();
				switch (feature->SelectDraw(a_stream)) {
				case GroupDraw::kSkip:
					return;
				case GroupDraw::kIndirect:
					{
						const render::annotation::ScopedEvent event{ "GrassOptimizations::Draw" };
						engine::RunInstancedDrawRoute([&] { feature->DrawShape(a_stream); });
						return;
					}
				case GroupDraw::kEngine:
					break;
				}
				func(a_renderer, a_mesh, a_startIndex, a_triangles, a_instances, a_vertexDesc, a_stream);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Set while CreateGrass runs; it draws its density tests from here.
		thread_local grass_optimizations::DensityRandom* densityRandom = nullptr;

		struct CreateGrass_Hook
		{
			static std::uint32_t thunk(RE::BGSGrassManager* a_manager, RE::CreateGrassParams* a_params)
			{
				auto* feature = GrassOptimizations::GetSingleton();
				const auto* world = feature->IsEnabled() && feature->IsHealthy() ? a_params->land->parentCell->worldSpace : nullptr;
				if (!world)
					return func(a_manager, a_params);
				grass_optimizations::DensityRandom random{ world->GetFormID(), a_params->cellX, a_params->cellY,
					static_cast<std::uint32_t>(a_params->block), *a_params->coord, a_params->grassParam->grassID };
				densityRandom = &random;
				const auto count = func(a_manager, a_params);
				densityRandom = nullptr;
				return count;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct DensityTest_Hook
		{
			static std::int32_t thunk(std::int32_t a_min, std::int32_t a_max)
			{
				return densityRandom ? densityRandom->Next() : func(a_min, a_max);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Closing every plugin frees the worker's files too.
		struct CloseAllTES_Hook
		{
			static void thunk(RE::TESDataHandler* a_data, bool a_force)
			{
				auto* feature = GrassOptimizations::GetSingleton();
				const bool restart = a_force && feature->IsPlacing();
				if (restart)
					feature->StopPlacement();
				func(a_data, a_force);
				if (restart)
					feature->StartPlacement();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// A worldspace change frees every grass shape.
		struct ClearGrass_Hook
		{
			static void thunk(RE::BGSGrassManager* a_manager)
			{
				GrassOptimizations::GetSingleton()->ReleaseFarGrass(*a_manager);
				func(a_manager);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		class LoadGameSink final : public RE::BSTEventSink<RE::TESLoadGameEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESLoadGameEvent&, RE::BSTEventSource<RE::TESLoadGameEvent>*) override
			{
				GrassOptimizations::GetSingleton()->ResetFarGrass();
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// The engine skips its group cull and draws every shape while both are 0.
		void SetEngineCull(bool a_enabled) noexcept
		{
			static const REL::Relocation<std::uint32_t*> cullerArena{ RE::ID::BSMultiStreamInstanceTriShape::CullGroupsInCullerArena };
			static const REL::Relocation<std::uint32_t*> subGroupArena{ RE::ID::BSMultiStreamInstanceTriShape::CullGroupsInSubGroupArena };
			for (auto* gate : { cullerArena.get(), subGroupArena.get() })
				std::atomic_ref{ *gate }.store(a_enabled ? 1u : 0u, std::memory_order_relaxed);
		}

		// The bound camera must be the one the depth and the cull use.
		[[nodiscard]] bool IsBoundCamera(const engine::WorldCameraRecord& a_camera) noexcept
		{
			const auto* context = engine::GetActiveContext();
			if (!context)
				return false;
			const auto& shadow = context->shadowState;
			return std::memcmp(shadow.cameraData.viewProjMat, &a_camera.ViewProjection, sizeof(a_camera.ViewProjection)) == 0 &&
			       shadow.posAdjust.x == a_camera.PosAdjust.x && shadow.posAdjust.y == a_camera.PosAdjust.y && shadow.posAdjust.z == a_camera.PosAdjust.z;
		}
	}

	GrassOptimizations* GrassOptimizations::GetSingleton()
	{
		static GrassOptimizations instance;
		return &instance;
	}

	void GrassOptimizations::Load()
	{
		constexpr std::array kSites{
			engine::CallSiteAnchor{
				.name = "BSBatchRenderer::Draw -> DrawInstancedTriShape",
				.function = RE::ID::BSBatchRenderer::Draw,
				.offset = { 0x52A, 0x52A, 0x52A },
				.target = RE::ID::BSGraphics::Renderer::DrawInstancedTriShape }
		};
		if (!engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Better Grass shader bindings are unavailable.");
			return;
		}
		if (!engine::RegisterPreDeferredPrePass(*this, [this] { SyncObjectMap(); SyncCulling(); SyncFarGrass(); })) {
			FailLoad("Better Grass needs the deferred prepass hook.");
			return;
		}
		if (const auto installed = engine::InstallCallSiteHooks<DrawGrassGroup_Hook>(kSites); !installed) {
			FailLoad("Better Grass draw hook unavailable: " + installed.error());
			return;
		}
		// Without these the scene stays off and grass inside objects stays.
		for (const auto& hook : engine::InstallOccluderSceneHooks()) {
			if (!hook.installed)
				Log()->warn("object clipping is off: hook {} unavailable ({})", hook.name, hook.detail);
		}
		InstallPlacementHooks();
	}

	void GrassOptimizations::InstallPlacementHooks()
	{
		const std::array sites{
			engine::CallSiteAnchor{
				.name = "BGSGrassManager::AddCellGrass -> CreateGrass",
				.function = RE::ID::BGSGrassManager::AddCellGrass,
				.offset = { 0x531, 0x572, 0x572 },
				.target = RE::ID::BGSGrassManager::CreateGrass },
			// NG and AE inline the density test.
			engine::CallSiteAnchor{
				.name = "BGSGrassManager density test -> BSRandom::Int",
				.function = REX::FModule::IsRuntimeOG() ? RE::ID::BGSGrassManager::CheckCreateFromDensity : RE::ID::BGSGrassManager::CreateGrass,
				.offset = { 0xB2, 0x30A, 0x30A },
				.target = RE::ID::BSRandom::Int }
		};
		// Without an owner, so it still cleans up after a quarantine.
		if (!render::RegisterPostSwap([this] { OnFrameBoundary(); })) {
			Log()->warn("grass placement is off: the frame boundary hook is unavailable");
			return;
		}
		for (const auto& hook : { engine::InstallDetourHook<CloseAllTES_Hook>(RE::ID::TESDataHandler::CloseAllTES, "TESDataHandler::CloseAllTES"),
				 engine::InstallDetourHook<ClearGrass_Hook>(RE::ID::BGSGrassManager::Clear, "BGSGrassManager::Clear") }) {
			if (!hook.installed) {
				Log()->warn("grass placement is off: hook {} unavailable ({})", hook.name, hook.detail);
				return;
			}
		}
		if (const auto installed = engine::InstallCallSiteHooks<CreateGrass_Hook, DensityTest_Hook>(sites); !installed) {
			Log()->warn("grass placement is off: {}", installed.error());
			return;
		}
		_placementHooked = true;
	}

	void GrassOptimizations::OnFrameBoundary()
	{
		if (const auto* main = RE::Main::GetSingleton(); main && main->quitGame) {
			_culler.Stop();
			return StopPlacement();
		}
		auto placed = _worker.TakePlaced();
		if (auto* manager = GetFarGrassManager()) {
			FeatureManager::Get().RunRuntimeCallback(*this, "Far grass", [&] {
				_farGrass.Stream(*manager, _worker, std::move(placed), _settings);
			});
		} else {
			_farGrass.Clear(_worker);
		}
	}

	RE::BGSGrassManager* GrassOptimizations::GetFarGrassManager() const noexcept
	{
		// The engine's own cull would show groups that far grass hides.
		if (!IsEnabled() || !_settings.FarGrassRadius || !_worker.IsRunning() || !_ownsCulling.load(std::memory_order_acquire))
			return nullptr;
		auto* manager = RE::BGSGrassManager::GetSingleton();
		return manager && manager->enabled ? manager : nullptr;
	}

	void GrassOptimizations::SyncFarGrass()
	{
		auto* manager = GetFarGrassManager();
		const auto camera = manager ? engine::GetCapturedWorldCameraRecord(engine::GetFrameCount()) : std::nullopt;
		if (camera)
			_farGrass.Sync(*manager, *camera, _settings);
		if (const auto cell = camera ? _farGrass.GetViewCell() : std::nullopt)
			_terrainMap.Update(cell->x, cell->y, _settings.FarGrassRadius);
		else
			_terrainMap.Release();
	}

	void GrassOptimizations::StopPlacement() noexcept
	{
		if (auto* manager = RE::BGSGrassManager::GetSingleton())
			_farGrass.Release(*manager, _worker);
		_worker.Stop();
	}

	void GrassOptimizations::OnDataLoaded()
	{
		engine::RegisterOccluderSceneSinks();
		if (!_placementHooked)
			return;
		_worker.Start();
		static LoadGameSink sink;
		if (auto* source = RE::TESLoadGameEvent::GetEventSource())
			source->RegisterSink(&sink);
	}

	void GrassOptimizations::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		_culler.Create(a_device);
		_objectMap.Create(a_device);
		_terrainMap.Create(a_device);
		engine::CreateOccluderBatchResources();
		_resourcesReady.store(true, std::memory_order_release);
	}

	void GrassOptimizations::OnEnabledChanged(bool a_enabled) noexcept
	{
		// Enabling waits for the next prepass, when no group is being culled.
		if (!a_enabled)
			ReturnCulling();
	}

	void GrassOptimizations::OnRuntimeQuarantined(std::string_view, std::string_view) noexcept
	{
		ReturnCulling();
		_objectMap.Release();
		_terrainMap.Release();
	}

	void GrassOptimizations::SyncObjectMap()
	{
		if (!IsEnabled() || !_settings.EnableObjectClipping || !_resourcesReady.load(std::memory_order_acquire))
			return _objectMap.Release();
		_objectMap.Update();
		if (GetDebugView())
			_objectMap.DrawPreview(engine::GetImmediateContext());
	}

	void GrassOptimizations::SyncCulling()
	{
		// A disable that raced the last takeover is settled here.
		if (!IsEnabled())
			return ReturnCulling();
		if (_ownsCulling.load(std::memory_order_relaxed) || !_resourcesReady.load(std::memory_order_acquire))
			return;
		auto* manager = RE::BGSGrassManager::GetSingleton();
		if (!manager)
			return;

		SetEngineCull(false);
		// Groups the engine culled last would otherwise stay invisible.
		grass_optimizations::ForEachGrassShape(*manager, [](RE::BSMultiStreamInstanceTriShape& a_shape) {
			for (auto* group : a_shape.groups) {
				if (group)
					group->visible = true;
			}
		});
		_ownsCulling.store(true, std::memory_order_release);
	}

	void GrassOptimizations::ReturnCulling() noexcept
	{
		if (_ownsCulling.exchange(false, std::memory_order_acq_rel))
			SetEngineCull(true);
	}

	GroupDraw GrassOptimizations::SelectDraw(const RE::BSGraphics::VertexBuffer* a_stream) noexcept
	{
		if (!_ownsCulling.load(std::memory_order_acquire))
			return GroupDraw::kEngine;

		const auto frame = engine::GetFrameCount();
		if (_culledFrame != frame) {
			_culled = false;
			const auto camera = engine::GetCapturedWorldCameraRecord(frame);
			auto* manager = RE::BGSGrassManager::GetSingleton();
			if (!camera || !manager || !IsBoundCamera(*camera)) {
				_foreignViewDraws.fetch_add(1, std::memory_order_relaxed);
				return GroupDraw::kEngine;
			}
			_culledFrame = frame;
			_camera = *camera;
			FeatureManager::Get().RunRuntimeCallback(*this, "Grass cull", [&] {
				_culled = _culler.Cull(*manager, _camera, _settings, _farGrass, _objectMap.GetView(), _terrainMap.GetView());
			});
			(_culled ? _culledFrames : _uncullableFrames).fetch_add(1, std::memory_order_relaxed);
		}
		if (!_culled)
			return GroupDraw::kEngine;
		if (!IsBoundCamera(_camera)) {
			_foreignViewDraws.fetch_add(1, std::memory_order_relaxed);
			return GroupDraw::kEngine;
		}
		return _culler.Find(a_stream);
	}

	void GrassOptimizations::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		const auto& draft = field.Values();
		if (const ui::Section section{ "grass-distance", { .title = "Distance" } }; section) {
			field(&Settings::RenderDistanceOverride, { .format = ui::DistanceFormat(draft.RenderDistanceOverride).c_str() });
			field(&Settings::EnableEdgeFade);
		}
		if (const ui::Section section{ "grass-density", { .title = "Density" } }; section) {
			field(&Settings::MinDensity, { .format = "%.1f%%", .scale = 100.0f });
			field(&Settings::FarClumpPixelSize, { .format = "%.1f px" });
			field(&Settings::MeshCostBias, { .format = "%.1f%%", .scale = 100.0f });
		}
		if (const ui::Section section{ "grass-far", { .title = "Far Grass" } }; section) {
			field(&Settings::FarGrassRadius);
			field(&Settings::FarGrassMemory);
			if (_farGrass.GetStats().memoryFull.load(std::memory_order_relaxed))
				ui::Text("Far grass hit its memory limit, so the farthest cells stay bare.", { .wrap = true });
		}
		if (const ui::Section section{ "grass-culling", { .title = "Culling" } }; section) {
			field(&Settings::EnableOcclusionCulling);
			field(&Settings::EnableObjectClipping);
		}
		if (const ui::Section section{ "grass-advanced", { .title = "Advanced", .collapsible = true, .collapsed = true } }; section) {
			{
				const ui::Disabled noFade{ !draft.EnableEdgeFade };
				field(&Settings::EdgeFadeFraction, { .format = "%.1f%%", .scale = 100.0f });
			}
			field(&Settings::InvisibleFadeCull, { .format = "%.2f" });
			field(&Settings::FullDetailPixelSize, { .format = "%.1f px" });
			field(&Settings::CostBiasStartDistance, { .format = ui::DistanceFormat(draft.CostBiasStartDistance).c_str() });
			{
				const ui::Disabled noOcclusion{ !draft.EnableOcclusionCulling };
				field(&Settings::OcclusionDepthBias, { .format = "%.1f%%", .scale = 100.0f });
				field(&Settings::OcclusionTightness, { .format = "%.2f" });
			}
			const ui::Disabled noClipping{ !draft.EnableObjectClipping };
			field(&Settings::ObjectClearance, { .format = ui::DistanceFormat(draft.ObjectClearance).c_str() });
		}
	}

	std::span<const FeatureDebugView> GrassOptimizations::GetDebugViews() const noexcept
	{
		static constexpr std::array views{
			FeatureDebugView{ .id = "object_map", .label = "Object map", .textureProvider = [](const Feature& a_feature) {
								 return static_cast<const GrassOptimizations&>(a_feature)._objectMap.GetPreview();
							 } }
		};
		return views;
	}

	void GrassOptimizations::OnDebugViewSelected(std::uint32_t) noexcept
	{
		_objectMap.InvalidatePreview();
	}

	void GrassOptimizations::DrawDebug()
	{
		const auto& stats = _culler.GetStats();
		const auto count = [](const auto& a_count) { return a_count.load(std::memory_order_relaxed); };
		ui::DrawTextField({ "grass-drawn", { .label = "Instances drawn" } }, std::format("{} of {}", count(stats.readbackSurviving), count(stats.readbackSubmitted)));
		ui::DrawTextField({ "grass-far-clumps", { .label = "Instances with a simpler clump" } }, std::to_string(count(stats.readbackFarClumps)));
		ui::DrawTextField({ "grass-clipped", { .label = "Instances inside objects" } }, std::to_string(count(stats.readbackClipped)));
		ui::DrawTextField({ "grass-groups", { .label = "Groups in view" } }, std::format("{} of {}", count(stats.visibleGroups), count(stats.groups)));
	}

	void GrassOptimizations::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		const auto& stats = _culler.GetStats();
		a_sink
			.Field("owns_culling", _ownsCulling.load(std::memory_order_relaxed))
			.Field("culled_frames", _culledFrames.load(std::memory_order_relaxed))
			.Field("uncullable_frames", _uncullableFrames.load(std::memory_order_relaxed))
			.Field("foreign_view_draws", _foreignViewDraws.load(std::memory_order_relaxed))
			.Field("shapes", stats.shapes.load(std::memory_order_relaxed))
			.Field("groups", stats.groups.load(std::memory_order_relaxed))
			.Field("groups_visible", stats.visibleGroups.load(std::memory_order_relaxed))
			.Field("instances", stats.instances.load(std::memory_order_relaxed))
			.Field("instances_submitted", stats.submitted.load(std::memory_order_relaxed))
			.Field("readback_submitted", stats.readbackSubmitted.load(std::memory_order_relaxed))
			.Field("readback_surviving", stats.readbackSurviving.load(std::memory_order_relaxed))
			.Field("readback_far_clumps", stats.readbackFarClumps.load(std::memory_order_relaxed))
			.Field("readback_clipped", stats.readbackClipped.load(std::memory_order_relaxed))
			.Field("object_map_redraws", _objectMap.Redraws())
			.Field("terrain_map_redraws", _terrainMap.Redraws())
			.Field("terrain_map_chunks", _terrainMap.Chunks())
			.Field("terrain_map_skipped", _terrainMap.Skipped());
		const auto& clumpStats = _culler.GetFarClumpStats();
		a_sink
			.Field("far_clump_meshes", clumpStats.simplified.load(std::memory_order_relaxed))
			.Field("far_clump_meshes_hand_made", clumpStats.handMade.load(std::memory_order_relaxed))
			.Field("far_clump_meshes_pending", clumpStats.pending.load(std::memory_order_relaxed))
			.Field("far_clump_meshes_whole", clumpStats.whole.load(std::memory_order_relaxed));
		const auto& farStats = _farGrass.GetStats();
		a_sink
			.Field("far_cells_wanted", farStats.wanted.load(std::memory_order_relaxed))
			.Field("far_cells_placed", farStats.placed.load(std::memory_order_relaxed))
			.Field("far_cells_attached", farStats.attached.load(std::memory_order_relaxed))
			.Field("far_groups", farStats.groups.load(std::memory_order_relaxed))
			.Field("far_instances", farStats.instances.load(std::memory_order_relaxed))
			.Field("far_record_bytes", farStats.recordBytes.load(std::memory_order_relaxed))
			.Field("far_uploads_queued", farStats.queuedUploads.load(std::memory_order_relaxed))
			.Field("far_evictions", farStats.evictions.load(std::memory_order_relaxed))
			.Field("far_memory_full", farStats.memoryFull.load(std::memory_order_relaxed));
		std::uint32_t fallbacks = 0;
		for (std::size_t i = 0; i < stats.fallbacks.size(); ++i) {
			const auto count = stats.fallbacks[i].load(std::memory_order_relaxed);
			fallbacks += count;
			a_sink.Field(std::string("fallback_") + std::string(grass_optimizations::kFallbackNames[i]), count);
		}
		a_sink.Field("fallback_groups", fallbacks);
		render::profiling::CollectPassTimings(a_sink, *this);
	}

	namespace
	{
		cs::AutoRegister<GrassOptimizations> _autoRegister;
	}
}
