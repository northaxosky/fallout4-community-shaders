#pragma once

#include "GrassPlacement.h"
#include "RE/B/BSModelDB.h"
#include "Utils/WorkerQueue.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace cs::features::grass_optimizations
{
	// LoadGrassType's own arguments, so both find the same entry loaded.
	[[nodiscard]] RE::BSModelDB::DBTraits::ArgsType GrassModelArgs() noexcept;

	struct GrassCell
	{
		RE::TESFormID world = 0;
		std::int32_t x = 0;
		std::int32_t y = 0;

		[[nodiscard]] bool operator==(const GrassCell&) const noexcept = default;
	};

	struct PlacedCell
	{
		GrassCell cell;
		// Only types whose model the worker holds.
		std::vector<GrassBatch> batches;
	};

	// Places the grass of cells that the game has not loaded. Main thread only.
	class GrassWorker
	{
	public:
		// Copies the forms, then waits while the worker opens its plugin files.
		void Start();
		// Forgets queued and finished cells, and every plugin file.
		void Stop() noexcept;
		[[nodiscard]] bool IsRunning() const noexcept { return _queue.IsRunning(); }

		// Ignored while the worker is stopped.
		void Request(const GrassCell& a_cell) { _queue.Push(a_cell); }
		// Drops the request unless the worker has begun it.
		void Cancel(const GrassCell& a_cell) noexcept { _queue.Cancel(a_cell); }
		// Every cell placed since the last call, in request order.
		[[nodiscard]] std::vector<PlacedCell> TakePlaced() { return _queue.TakeResults(); }

	private:
		// Loads the model on first use; false when the game would draw nothing.
		[[nodiscard]] bool HoldModel(const GrassForms& a_forms, RE::TESFormID a_grass);

		// The worker's while it runs; null for a model that did not load.
		std::unordered_map<RE::TESFormID, RE::BSModelDB::Handle> _models;
		util::WorkerQueue<GrassCell, PlacedCell> _queue;
	};
}
