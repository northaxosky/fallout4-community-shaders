#pragma once

#include "Render/Occlusion/OrthoFrustum.h"
#include "Render/Occlusion/PrecipitationOcclusion.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

struct ID3D11DepthStencilView;

namespace RE
{
	class BSGeometry;
}

namespace cs::engine
{
	// Attached cells' occluders, kept by engine events; render thread.

	// Load: detours the reference parent, 3D and transform setters.
	[[nodiscard]] std::vector<HookInstall> InstallOccluderSceneHooks();

	// Data loaded: sinks cell attach and detach.
	void RegisterOccluderSceneSinks();

	// Whether the scene runs and follows every change.
	[[nodiscard]] bool OccluderSceneActive() noexcept;

	// Each frame the batch may capture: applies events; ignores the grid cut.
	void SyncOccluderScene(const OccluderPolicy& a_policy);

	// While the batch cannot capture: drops every leaf; the next sync rebuilds.
	void ClearOccluderScene();

	// Any thread: the next sync re-walks every attached cell.
	void RequestOccluderSceneRebuild() noexcept;

	// Walk thread, batch capture: feeds engine-drawn leaves that reach a_frustum.
	void FeedOccluderScene(const OrthoFrustum& a_frustum, const OccluderPolicy& a_policy, const std::function<void(RE::BSGeometry&)>& a_feed);

	enum class OccluderSceneCoverage : std::uint8_t
	{
		// The stock feed's: no held cell lies at or below this node.
		kNone,
		// A held cell root: the scene feeds and draws everything below it.
		kCell,
		// Above held cell roots: the scene covers those, the stock feed the rest.
		kPartial
	};

	// Walk thread, in a batch capture: how the scene covers a scene-graph node.
	[[nodiscard]] OccluderSceneCoverage OccluderSceneCoverageOf(const RE::NiAVObject& a_node);

	// After the engine's pass: culls the records on the GPU and draws them.
	void DrawOccluderScene(
		const OrthoFrustum& a_frustum,
		const OccluderPolicy& a_policy,
		ID3D11DepthStencilView* a_target,
		std::uint32_t a_extent);

	// Validation: diffs the scene against the stock and batch sets; logs both.
	void CheckOccluderScene(
		std::span<const RE::NiPointer<RE::BSGeometry>> a_reached,
		std::span<const RE::NiPointer<RE::BSGeometry>> a_fed,
		const OrthoFrustum& a_frustum,
		const OccluderPolicy& a_policy);

	struct OccluderSceneStats
	{
		// Queue overflows, each answered by a rebuild.
		std::atomic<std::uint64_t> overflows{ 0 };
		// As of the last sync.
		std::atomic<std::uint32_t> leaves{ 0 };
		std::atomic<std::uint32_t> records{ 0 };
		std::atomic<std::uint32_t> fallback{ 0 };
		std::atomic<std::uint32_t> engineOnly{ 0 };
		std::atomic<std::uint32_t> pending{ 0 };
		std::atomic<std::uint32_t> refs{ 0 };
		std::atomic<std::uint32_t> cells{ 0 };
		// Releases the engine garbage could not take yet; retried each sync.
		std::atomic<std::uint32_t> releaseRetries{ 0 };
		// Last set check; see CheckOccluderScene.
		std::atomic<std::uint32_t> setExtra{ 0 };
		std::atomic<std::uint32_t> setMissing{ 0 };
		std::atomic<std::uint32_t> setExtraTransient{ 0 };
		std::atomic<std::uint32_t> setMissingTransient{ 0 };
		std::atomic<std::uint32_t> setFedMissing{ 0 };
		// Reached geometry outside every held cell: the stock feed's.
		std::atomic<std::uint32_t> setOutside{ 0 };
	};

	[[nodiscard]] OccluderSceneStats& GetOccluderSceneStats() noexcept;

	// Scene sizes and the last set check under scene_ and set_ keys.
	void CollectOccluderSceneTelemetry(telemetry::Sink& a_sink);
}
