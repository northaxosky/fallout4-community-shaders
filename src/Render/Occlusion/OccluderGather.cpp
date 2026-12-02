#include "Render/Occlusion/OccluderGather.h"

#include "Render/Occlusion/OccluderScene.h"
#include "Render/Occlusion/OccluderWalk.h"
#include "Render/Occlusion/OrthoFrustum.h"
#include "Telemetry/Telemetry.h"

#include <cstdint>
#include <utility>

namespace cs::engine
{
	namespace
	{
		// The culling group is engine-owned; only its Add entry is called.
		struct CullingGroup;

		// The loop that adds each unculled child of the scene root to the group.
		constexpr CallSiteAnchor kSceneRootAdd{
			.name = "BSShaderUtil::AccumulateScene -> BSCullingGroup::Add (scene root children)",
			.function = RE::ID::BSShaderUtil::AccumulateScene,
			.offset = { 0x259, 0x319, 0x319 },
			.target = RE::ID::BSCullingGroup::Add
		};

		struct GatherCounters
		{
			std::uint64_t tested = 0;
			std::uint64_t culled = 0;
			std::uint64_t leaves = 0;
			std::uint64_t pruned = 0;
		};

		constexpr std::size_t kUpdateWorldBoundSlot = 0x33;

		// FO4: only NiNode's own UpdateWorldBound merges every child into the bound.
		[[nodiscard]] bool BoundEnclosesChildren(const RE::NiNode& a_node) noexcept
		{
			static const auto stock = reinterpret_cast<const std::uintptr_t*>(
				REL::Relocation<std::uintptr_t>{ RE::VTABLE::NiNode[0] }.address())[kUpdateWorldBoundSlot];
			const auto* vtable = *reinterpret_cast<const std::uintptr_t* const*>(&a_node);
			return vtable[kUpdateWorldBoundSlot] == stock && !a_node.HasFlag(RE::NiAVObject::Flag::kFixedWorldBound);
		}

		// Fade nodes and geometry are what the culler frustum-tests, fades and expands.
		[[nodiscard]] RE::NiNode* AsContainer(RE::NiAVObject& a_object) noexcept
		{
			return a_object.IsFadeNode() ? nullptr : a_object.IsNode();
		}

		// The stock container flatten; a_scene skips cells the batch covers.
		template <class Add>
		void FeedLeaves(RE::NiNode& a_container, const OrthoFrustum& a_frustum, const Add& a_add, GatherCounters& a_counters, bool a_scene)
		{
			for (const auto& entry : a_container.children) {
				auto* child = entry.get();
				if (!child || child->GetAppCulled() || walk::gate::UnusableBound(*child))
					continue;
				const bool leaf = child->IsGeometry() || child->IsFadeNode();
				auto* node = leaf ? nullptr : child->IsNode();
				if (!leaf && !node)
					continue;
				// Cells under a shared container are the scene's; the rest go to the culler.
				const auto coverage = a_scene && node ? OccluderSceneCoverageOf(*node) : OccluderSceneCoverage::kNone;
				if (coverage == OccluderSceneCoverage::kCell)
					continue;
				// FO4: the culler keeps kAlwaysDraw entries whatever their bound.
				const bool prunable = !child->HasFlag(RE::NiAVObject::Flag::kAlwaysDraw) && (leaf || BoundEnclosesChildren(*node));
				if (prunable && BoundOutside(a_frustum, child->worldBound)) {
					++a_counters.pruned;
					continue;
				}
				if (leaf) {
					a_add(child, &child->worldBound);
					++a_counters.leaves;
				} else {
					FeedLeaves(*node, a_frustum, a_add, a_counters, coverage == OccluderSceneCoverage::kPartial);
				}
			}
		}

		struct SceneRootAdd
		{
			static std::int64_t thunk(
				CullingGroup* a_group,
				RE::NiAVObject* a_root,
				const RE::NiBound* a_bound,
				std::uint8_t a_flags)
			{
				const auto* capture = GetActiveCaptureOnWalkThread();
				auto* container = capture && capture->camera && a_root && !a_flags ? AsContainer(*a_root) : nullptr;
				if (!container)
					return func(a_group, a_root, a_bound, a_flags);

				const ScopedCaptureTimer timer{ GetCaptureTimings().gather };
				GatherCounters counters;
				const auto add = [&](RE::NiAVObject* a_leaf, const RE::NiBound* a_leafBound) { func(a_group, a_leaf, a_leafBound, 0); };
				// The scene owns only containers holding attached cells.
				const auto coverage = capture->batchMode == OccluderBatchMode::kBatch ? OccluderSceneCoverageOf(*container) : OccluderSceneCoverage::kNone;
				if (coverage != OccluderSceneCoverage::kNone) {
					if (!std::exchange(capture->sceneFed, true)) {
						const ScopedCaptureTimer feed{ GetCaptureTimings().feed };
						FeedOccluderScene(MakeFrustum(*capture->camera), capture->occluders, [&](RE::BSGeometry& a_leaf) {
							add(&a_leaf, &a_leaf.worldBound);
							++counters.leaves;
						});
					}
					if (coverage == OccluderSceneCoverage::kPartial)
						FeedLeaves(*container, MakeFrustum(*capture->camera), add, counters, true);
				} else if (!walk::gate::UnusableBound(*a_root)) {
					++counters.tested;
					const auto frustum = MakeFrustum(*capture->camera);
					if (BoundOutside(frustum, a_root->worldBound)) {
						++counters.culled;
					} else {
						FeedLeaves(*container, frustum, add, counters, false);
					}
				}

				if (telemetry::pump::Enabled()) {
					auto& stats = GetGatherStats();
					stats.rootsTested.fetch_add(counters.tested, std::memory_order_relaxed);
					stats.rootsCulled.fetch_add(counters.culled, std::memory_order_relaxed);
					stats.leavesFed.fetch_add(counters.leaves, std::memory_order_relaxed);
					stats.nodesPruned.fetch_add(counters.pruned, std::memory_order_relaxed);
				}
				return 0;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	HookInstall InstallOccluderGatherHook()
	{
		return InstallCallSiteHook(kSceneRootAdd, &stl::write_thunk_call<SceneRootAdd>);
	}
}
