#pragma once

#include "GrassCuller.h"
#include "GrassOptimizationsSettings.h"
#include "GrassWorker.h"
#include "RE/B/BSMultiStreamInstanceTriShape.h"
#include "RE/B/BSTArray.h"
#include "RE/N/NiPointer.h"
#include "Render/FrameBuffer.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cs::features::grass_optimizations
{
	// Written on the main thread, read by telemetry and the menu.
	struct FarStats
	{
		std::atomic<std::uint32_t> wanted{ 0 };
		std::atomic<std::uint32_t> placed{ 0 };
		std::atomic<std::uint32_t> attached{ 0 };
		std::atomic<std::uint32_t> groups{ 0 };
		std::atomic<std::uint32_t> instances{ 0 };
		std::atomic<std::uint64_t> recordBytes{ 0 };
		// Groups that wait for their upload to be queued or to attach.
		std::atomic<std::uint32_t> queuedUploads{ 0 };
		// Placed cells removed, for any reason.
		std::atomic<std::uint32_t> evictions{ 0 };
		// The memory limit keeps cells inside the radius without grass.
		std::atomic_bool memoryFull{ false };
	};

	// Streams grass for unloaded cells. Main thread only, except RequestReset.
	class FarGrass
	{
	public:
		// Before the prepass: hands cells over to the engine and sets the fade.
		void Sync(RE::BGSGrassManager& a_manager, const engine::WorldCameraRecord& a_camera, const Settings& a_settings);
		// After the frame: takes placed cells, uploads, requests and evicts.
		void Stream(RE::BGSGrassManager& a_manager, GrassWorker& a_worker, std::vector<PlacedCell> a_placed, const Settings& a_settings);

		// Removes every group and returns the fade; safe to repeat.
		void Clear(GrassWorker& a_worker) noexcept;
		// Clear, then lets go of the shapes the engine is about to drop.
		void Release(RE::BGSGrassManager& a_manager, GrassWorker& a_worker) noexcept;
		// Any thread. The next Stream starts over.
		void RequestReset() noexcept { _reset.store(true, std::memory_order_release); }

		struct ViewCell
		{
			std::int32_t x;
			std::int32_t y;
		};
		// The camera's cell from the last Sync; empty indoors.
		[[nodiscard]] std::optional<ViewCell> GetViewCell() const noexcept { return _view ? std::optional{ ViewCell{ _view->x, _view->y } } : std::nullopt; }
		// Empty while the engine's own fade is in place.
		[[nodiscard]] std::optional<Fade> GetFade() const noexcept { return _fade; }
		// The grass form behind an engine grass type ID, near or far.
		[[nodiscard]] RE::TESFormID FindForm(std::uint32_t a_grassID) const noexcept;
		[[nodiscard]] const FarStats& GetStats() const noexcept { return _stats; }

	private:
		using Shape = RE::BSMultiStreamInstanceTriShape;

		enum class State : std::uint8_t
		{
			kRequested,  // the worker has it
			kPlaced,     // some groups are not queued yet
			kQueued,     // every group is with the engine
			kAttached,   // every group is attached and uploaded
		};

		// The only owner of a cell's groups. The engine keeps handles' address.
		struct Cell
		{
			std::int32_t x = 0;
			std::int32_t y = 0;
			State state = State::kRequested;
			bool shown = false;
			std::size_t bytes = 0;
			std::vector<GrassBatch> batches;
			std::size_t nextBatch = 0;
			std::size_t nextRecord = 0;
			// The engine attaches in queue order: handle n belongs to shape n.
			RE::BSTArray<std::uint32_t> handles;
			std::vector<Shape*> shapes;
		};
		using Cells = std::unordered_map<std::uint64_t, Cell>;

		struct View
		{
			RE::TESFormID world = 0;
			std::int32_t x = 0;
			std::int32_t y = 0;
		};

		struct Offset
		{
			std::int32_t x;
			std::int32_t y;
			std::int32_t distance;  // squared
		};

		struct UploadBudget
		{
			std::size_t bytes;
			std::uint32_t groups;
		};

		void SetFade(const RE::BGSGrassManager& a_manager, const Settings& a_settings);
		void RestoreFade() noexcept;
		// The loaded cells whose own grass is complete, or was rejected.
		void FindEngineCells();
		void ShowCells(bool a_exterior);
		void SetRadius(std::int32_t a_radius);
		void Accept(PlacedCell& a_placed);
		void Evict(GrassWorker& a_worker, const View& a_view, std::size_t a_memory);
		void Request(GrassWorker& a_worker, const View& a_view, std::size_t a_memory);
		void Upload(RE::BGSGrassManager& a_manager, const View& a_view);
		// False when the budget ran out first.
		[[nodiscard]] bool UploadCell(RE::BGSGrassManager& a_manager, Cell& a_cell, UploadBudget& a_budget);
		[[nodiscard]] Shape* GetShape(RE::BGSGrassManager& a_manager, RE::TESFormID a_grass, std::int32_t a_blockX, std::int32_t a_blockY);
		Cells::iterator Remove(GrassWorker& a_worker, Cells::iterator a_cell) noexcept;
		[[nodiscard]] Cells::iterator Farthest(const View& a_view) noexcept;

		Cells _cells;
		RE::TESFormID _world = 0;
		std::optional<View> _view;
		// The wanted square, nearest first.
		std::vector<Offset> _offsets;
		std::int32_t _radius = -1;
		std::size_t _bytes = 0;

		// Finished in this frame, and in this frame and the one before.
		std::vector<std::uint64_t> _finished;
		std::vector<std::uint64_t> _engineCells;

		// Null where the engine made no shape.
		std::map<std::tuple<RE::TESFormID, std::int32_t, std::int32_t>, RE::NiPointer<Shape>> _shapes;
		std::unordered_map<RE::TESFormID, std::uint32_t> _grassIDs;

		std::optional<Fade> _fade;
		std::atomic_bool _reset{ false };
		FarStats _stats;
	};
}
