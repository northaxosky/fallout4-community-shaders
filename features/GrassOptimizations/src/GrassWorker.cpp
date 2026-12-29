#include "GrassWorker.h"

#include "Log.h"

#include <algorithm>
#include <exception>
#include <future>
#include <utility>

namespace cs::features::grass_optimizations
{
	namespace
	{
		auto* L = log::Get("cs.feature.grassoptimizations.worker");
	}

	RE::BSModelDB::DBTraits::ArgsType GrassModelArgs() noexcept
	{
		RE::BSModelDB::DBTraits::ArgsType args{};
		args.loadLevel = 3;
		args.loadTextures = 1;
		return args;
	}

	void GrassWorker::Start()
	{
		Stop();
		auto forms = CopyGrassForms();
		// A data reset closes the plugins while no form exists.
		if (forms.textures.empty())
			return;
		std::promise<void> opened;
		// The first open of a file on a thread writes to a map without a lock.
		const auto ready = opened.get_future();
		try {
			_queue.Start([this, forms = std::move(forms), opened = std::move(opened)]() mutable {
				std::unordered_map<RE::TESFormID, GrassWorld> worlds;
				try {
					worlds = OpenGrassWorlds();
				} catch (const std::exception& error) {
					L->error("Could not open the plugins for grass: {}", error.what());
				}
				opened.set_value();
				return [this, forms = std::move(forms), worlds = std::move(worlds), reader = engine::CellReader{}](const GrassCell& a_cell) mutable {
					PlacedCell placed{ .cell = a_cell, .batches = {} };
					try {
						if (const auto world = worlds.find(a_cell.world); world != worlds.end())
							placed.batches = PlaceCellGrass(forms, world->second, reader, a_cell.x, a_cell.y);
						std::erase_if(placed.batches, [&](const GrassBatch& a_batch) { return !HoldModel(forms, a_batch.grass); });
					} catch (const std::exception& error) {
						L->error("Could not place grass in cell {:08X} ({}, {}): {}", a_cell.world, a_cell.x, a_cell.y, error.what());
					}
					return placed;
				};
			});
		} catch (const std::exception& error) {
			L->error("Could not start the grass worker: {}", error.what());
			return;
		}
		ready.wait();
	}

	void GrassWorker::Stop() noexcept
	{
		_queue.Stop();
		// Main thread, like the engine's own release of a grass model.
		for (auto& [grass, model] : _models) {
			if (model)
				RE::BSModelDB::Release(model);
		}
		_models.clear();
	}

	bool GrassWorker::HoldModel(const GrassForms& a_forms, RE::TESFormID a_grass)
	{
		const auto [entry, added] = _models.try_emplace(a_grass, nullptr);
		if (!added)
			return entry->second;
		const auto path = a_forms.models.find(a_grass);
		if (path == a_forms.models.end())
			return false;
		const auto error = RE::BSModelDB::Demand(path->second.c_str(), entry->second, GrassModelArgs());
		if (error != RE::BSResource::ErrorCode::kNone || !entry->second)
			L->warn("Grass {:08X} has no model: {} ({})", a_grass, path->second, std::to_underlying(error));
		return entry->second;
	}
}
