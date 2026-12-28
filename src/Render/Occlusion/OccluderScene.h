#pragma once

#include "Render/Occlusion/OccluderBatch.h"
#include "Render/Occlusion/OrthoFrustum.h"
#include "Render/Occlusion/PrecipitationOcclusion.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace RE
{
	class BSGeometry;
}

namespace cs::engine
{
	// Attached cells' occluders, kept by engine events; render thread.

	enum class OccluderConsumer : std::uint8_t
	{
		kSkylighting,
		kGrassOptimizations,
		kCount
	};

	// Load: detours the reference parent, 3D and transform setters once.
	[[nodiscard]] std::vector<HookInstall> InstallOccluderSceneHooks();

	// Data loaded: sinks cell attach and detach.
	void RegisterOccluderSceneSinks();

	// Whether the scene runs and follows every change.
	[[nodiscard]] bool OccluderSceneActive() noexcept;

	// Render thread, each frame a consumer draws: syncs once; ignores the grid cut.
	void RequestOccluderScene(OccluderConsumer a_consumer, const OccluderPolicy& a_policy);

	// While a consumer cannot draw; the last one out drops every leaf.
	void DropOccluderScene(OccluderConsumer a_consumer);

	// Render thread: advances when the held set or a held record changes.
	[[nodiscard]] std::uint64_t OccluderSceneRevision() noexcept;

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

	// Render thread, after a request: culls the records on the GPU and draws them.
	void DrawOccluderScene(const OccluderDraw& a_draw);

	// Validation: diffs the scene against the stock and batch sets; logs both.
	void CheckOccluderScene(
		std::span<const RE::NiPointer<RE::BSGeometry>> a_reached,
		std::span<const RE::NiPointer<RE::BSGeometry>> a_fed,
		const OrthoFrustum& a_frustum,
		const OccluderPolicy& a_policy);

	// Scene sizes and the last set check under scene_ and set_ keys.
	void CollectOccluderSceneTelemetry(telemetry::Sink& a_sink);
}
