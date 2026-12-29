#include "FarGrass.h"

#include "RE/B/BGSGrassManager.h"
#include "RE/C/CellGrassData.h"
#include "RE/E/ExtraCellGrassData.h"
#include "RE/E/ExtraDataList.h"
#include "RE/G/GrassParam.h"
#include "RE/G/GridCellArray.h"
#include "RE/S/Setting.h"
#include "RE/T/TES.h"
#include "RE/T/TESGrass.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWorldSpace.h"
#include "Render/EngineHeaps.h"
#include "World/LoadedCells.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace cs::features::grass_optimizations
{
	namespace
	{
		// Few, so that a teleport waits only for these.
		constexpr std::ptrdiff_t kMaxRequests = 4;
		// The engine copies uploads through one 4 MiB staging buffer.
		constexpr std::size_t kUploadBytes = std::size_t{ 4 } << 20;
		// The engine tracks 4,096 pending buffers.
		constexpr std::uint32_t kUploadGroups = 512;
		constexpr std::uint32_t kHalvesPerInstance = 16;
		// No grass form has this index, so far and near shapes never merge.
		constexpr std::uint32_t kFarGrassID = 0xFF000000;
		constexpr std::size_t kMiB = std::size_t{ 1 } << 20;

		std::int32_t Distance(std::int32_t a_x, std::int32_t a_y) noexcept
		{
			return a_x * a_x + a_y * a_y;
		}

		void SetFadeParameters(float a_start, float a_end)
		{
			static const REL::Relocation<void (*)(float, float, float, float)> func{ RE::ID::BSGrassShaderProperty::SetFadeParameters };
			func(0.0f, 0.0f, a_start, a_end);
		}

		bool IsUploaded(const RE::BSMultiStreamInstanceTriShape& a_shape, std::uint32_t a_handle) noexcept
		{
			const auto* group = a_handle < a_shape.groups.size() ? a_shape.groups[a_handle] : nullptr;
			return group && engine::IsUploaded(group->instanceData);
		}

		// Null until the engine has placed the cell's grass, even if none.
		const RE::ExtraCellGrassData* GetPlacedGrass(const RE::TESObjectCELL& a_cell) noexcept
		{
			auto* data = a_cell.extraList ? a_cell.extraList->GetByType<RE::ExtraCellGrassData>() : nullptr;
			return data && !std::atomic_ref{ data->loadTask }.load(std::memory_order_acquire) ? data : nullptr;
		}

		bool IsUploaded(const RE::ExtraCellGrassData& a_grass) noexcept
		{
			return std::ranges::all_of(a_grass.grassData, [](const RE::CellGrassData* a_entry) {
				return !a_entry || !a_entry->shape ||
				       std::ranges::all_of(a_entry->groups, [&](std::uint32_t a_handle) { return IsUploaded(*a_entry->shape, a_handle); });
			});
		}
	}

	void FarGrass::Sync(RE::BGSGrassManager& a_manager, const engine::WorldCameraRecord& a_camera, const Settings& a_settings)
	{
		const auto* tes = RE::TES::GetSingleton();
		const bool exterior = tes && !tes->interiorCell && tes->worldSpace;
		_view.reset();
		if (exterior) {
			const auto eye = engine::CameraWorldOrigin(a_camera);
			_view = { tes->worldSpace->GetFormID(),
				static_cast<std::int32_t>(std::floor(eye.x / engine::kCellSize)),
				static_cast<std::int32_t>(std::floor(eye.y / engine::kCellSize)) };
			SetFade(a_manager, a_settings);
		} else {
			RestoreFade();
		}
		FindEngineCells();
		ShowCells(exterior && _view->world == _world);
	}

	void FarGrass::SetFade(const RE::BGSGrassManager& a_manager, const Settings& a_settings)
	{
		static const auto* rangeSetting = RE::GetINISetting("fGrassFadeRange:Grass");
		float end = std::max(a_manager.grassRadius, static_cast<float>(a_settings.FarGrassRadius) * engine::kCellSize);
		if (a_settings.RenderDistanceOverride > 0.0f)
			end = std::min(end, a_settings.RenderDistanceOverride);
		const float start = std::max(end - (rangeSetting ? rangeSetting->GetFloat() : 0.0f), 0.0f);
		// The engine rewrites the fade when the cell grid changes.
		SetFadeParameters(start, end);
		_fade = { start, end };
	}

	void FarGrass::RestoreFade() noexcept
	{
		if (!_fade)
			return;
		_fade.reset();
		if (auto* manager = RE::BGSGrassManager::GetSingleton())
			manager->UpdateFadeParameters();
	}

	void FarGrass::FindEngineCells()
	{
		const auto previous = std::exchange(_finished, {});
		const auto* tes = RE::TES::GetSingleton();
		const auto* grid = tes && !tes->interiorCell ? tes->gridCells : nullptr;
		if (grid && grid->gridCell) {
			for (std::uint32_t i = 0; i < grid->dimension * grid->dimension; ++i) {
				auto* cell = grid->gridCell[i].cell;
				const auto* grass = cell && cell->worldSpace == tes->worldSpace ? GetPlacedGrass(*cell) : nullptr;
				if (!grass)
					continue;
				const auto key = engine::CellKey(cell->GetDataX(), cell->GetDataY());
				if (std::ranges::contains(_engineCells, key) || IsUploaded(*grass))
					_finished.push_back(key);
			}
		}
		// The groups a cell queued last attach in the update between two frames.
		_engineCells.clear();
		std::ranges::copy_if(_finished, std::back_inserter(_engineCells), [&](std::uint64_t a_key) { return std::ranges::contains(previous, a_key); });
	}

	void FarGrass::ShowCells(bool a_exterior)
	{
		std::uint32_t placed = 0, attached = 0, groups = 0, instances = 0, queued = 0;
		for (auto& [key, cell] : _cells) {
			const auto count = cell.handles.size();
			const auto settled = cell.state == State::kAttached;
			if (cell.state == State::kQueued && count == cell.shapes.size()) {
				bool uploaded = true;
				for (std::uint32_t i = 0; i < count && uploaded; ++i)
					uploaded = IsUploaded(*cell.shapes[i], cell.handles[i]);
				if (uploaded)
					cell.state = State::kAttached;
			}
			const bool show = a_exterior && cell.state == State::kAttached && !std::ranges::contains(_engineCells, key);
			// Fresh groups start visible, and the engine's draw waits for uploads.
			if (!settled || show != cell.shown) {
				for (std::uint32_t i = 0; i < count; ++i)
					cell.shapes[i]->groups[cell.handles[i]]->visible = show;
				cell.shown = show;
			}

			placed += cell.state != State::kRequested;
			groups += count;
			if (cell.state == State::kAttached) {
				++attached;
				instances += static_cast<std::uint32_t>(cell.bytes / sizeof(GrassRecord));
			}
			queued += static_cast<std::uint32_t>(cell.shapes.size() - count + cell.batches.size() - cell.nextBatch);
		}
		_stats.wanted.store(a_exterior ? static_cast<std::uint32_t>(_offsets.size()) : 0, std::memory_order_relaxed);
		_stats.placed.store(placed, std::memory_order_relaxed);
		_stats.attached.store(attached, std::memory_order_relaxed);
		_stats.groups.store(groups, std::memory_order_relaxed);
		_stats.instances.store(instances, std::memory_order_relaxed);
		_stats.recordBytes.store(_bytes, std::memory_order_relaxed);
		_stats.queuedUploads.store(queued, std::memory_order_relaxed);
	}

	void FarGrass::Stream(RE::BGSGrassManager& a_manager, GrassWorker& a_worker, std::vector<PlacedCell> a_placed, const Settings& a_settings)
	{
		if (_reset.exchange(false, std::memory_order_acq_rel))
			Clear(a_worker);
		for (auto& placed : a_placed)
			Accept(placed);
		// Nothing moves while the world is not rendered.
		const auto view = std::exchange(_view, std::nullopt);
		if (!view)
			return;
		if (_world != view->world) {
			Clear(a_worker);
			_world = view->world;
		}

		auto radius = a_settings.FarGrassRadius;
		if (a_settings.RenderDistanceOverride > 0.0f)
			radius = std::min(radius, static_cast<std::int32_t>(std::ceil(a_settings.RenderDistanceOverride / engine::kCellSize)));
		SetRadius(radius);
		const auto memory = static_cast<std::size_t>(a_settings.FarGrassMemory) * kMiB;
		Evict(a_worker, *view, memory);
		Request(a_worker, *view, memory);
		Upload(a_manager, *view);
	}

	void FarGrass::SetRadius(std::int32_t a_radius)
	{
		if (_radius == a_radius)
			return;
		_radius = a_radius;
		_offsets.clear();
		for (auto y = -a_radius; y <= a_radius; ++y) {
			for (auto x = -a_radius; x <= a_radius; ++x)
				_offsets.push_back({ x, y, Distance(x, y) });
		}
		std::ranges::stable_sort(_offsets, {}, &Offset::distance);
	}

	void FarGrass::Accept(PlacedCell& a_placed)
	{
		if (a_placed.cell.world != _world)
			return;
		const auto found = _cells.find(engine::CellKey(a_placed.cell.x, a_placed.cell.y));
		// Evicted, or answered already.
		if (found == _cells.end() || found->second.state != State::kRequested)
			return;
		auto& cell = found->second;
		cell.state = State::kPlaced;
		cell.batches = std::move(a_placed.batches);
		for (const auto& batch : cell.batches)
			cell.bytes += batch.records.size() * sizeof(GrassRecord);
		_bytes += cell.bytes;
	}

	FarGrass::Cells::iterator FarGrass::Farthest(const View& a_view) noexcept
	{
		auto farthest = _cells.end();
		std::int32_t distance = -1;
		for (auto cell = _cells.begin(); cell != _cells.end(); ++cell) {
			const auto candidate = Distance(cell->second.x - a_view.x, cell->second.y - a_view.y);
			if (cell->second.bytes && candidate > distance) {
				farthest = cell;
				distance = candidate;
			}
		}
		return farthest;
	}

	void FarGrass::Evict(GrassWorker& a_worker, const View& a_view, std::size_t a_memory)
	{
		for (auto cell = _cells.begin(); cell != _cells.end();) {
			const auto ring = std::max(std::abs(cell->second.x - a_view.x), std::abs(cell->second.y - a_view.y));
			cell = ring > _radius + 1 ? Remove(a_worker, cell) : std::next(cell);
		}
		// Only a lowered limit gets here; one cell may overshoot.
		while (_bytes > a_memory) {
			const auto farthest = Farthest(a_view);
			if (_bytes - farthest->second.bytes < a_memory)
				break;
			Remove(a_worker, farthest);
		}
	}

	void FarGrass::Request(GrassWorker& a_worker, const View& a_view, std::size_t a_memory)
	{
		auto free = kMaxRequests - std::ranges::count(_cells, State::kRequested, [](const auto& a_cell) { return a_cell.second.state; });
		_stats.memoryFull.store(false, std::memory_order_relaxed);
		// Cells the engine draws come last; they fill the gap when it drops them.
		for (const bool engineCells : { false, true }) {
			for (const auto& offset : _offsets) {
				if (free <= 0)
					return;
				const auto x = a_view.x + offset.x;
				const auto y = a_view.y + offset.y;
				const auto key = engine::CellKey(x, y);
				if (_cells.contains(key) || std::ranges::contains(_engineCells, key) != engineCells)
					continue;
				// A nearer cell takes the place of a farther one.
				while (_bytes >= a_memory) {
					const auto farthest = Farthest(a_view);
					if (farthest == _cells.end() || Distance(farthest->second.x - a_view.x, farthest->second.y - a_view.y) <= offset.distance) {
						_stats.memoryFull.store(true, std::memory_order_relaxed);
						return;
					}
					Remove(a_worker, farthest);
				}
				auto& cell = _cells.try_emplace(key).first->second;
				cell.x = x;
				cell.y = y;
				a_worker.Request({ _world, x, y });
				--free;
			}
		}
	}

	void FarGrass::Upload(RE::BGSGrassManager& a_manager, const View& a_view)
	{
		UploadBudget budget{ kUploadBytes, kUploadGroups };
		for (const auto& offset : _offsets) {
			const auto found = _cells.find(engine::CellKey(a_view.x + offset.x, a_view.y + offset.y));
			if (found != _cells.end() && found->second.state == State::kPlaced && !UploadCell(a_manager, found->second, budget))
				return;
		}
	}

	bool FarGrass::UploadCell(RE::BGSGrassManager& a_manager, Cell& a_cell, UploadBudget& a_budget)
	{
		for (; a_cell.nextBatch < a_cell.batches.size(); ++a_cell.nextBatch, a_cell.nextRecord = 0) {
			auto& batch = a_cell.batches[a_cell.nextBatch];
			auto* shape = GetShape(a_manager, batch.grass, a_cell.x / kBlockCells, a_cell.y / kBlockCells);
			if (!shape)
				continue;
			const auto& origin = shape->local.translate;
			while (a_cell.nextRecord < batch.records.size()) {
				const auto count = std::min<std::size_t>(batch.records.size() - a_cell.nextRecord, std::max(shape->maxInstancesPerGroup, 1u));
				const auto bytes = count * sizeof(GrassRecord);
				if (!a_budget.groups || bytes > a_budget.bytes)
					return false;
				const Shape::GroupHeader header{
					.boundCenter = batch.boundCenter + origin,
					.boundExtent = batch.boundExtent,
					.triangleCount = static_cast<std::uint32_t>(count) * shape->trianglesPerInstance,
					.instanceCount = static_cast<std::uint32_t>(count),
					.floatsPerInstance = kHalvesPerInstance
				};
				a_cell.shapes.push_back(shape);
				shape->AddGroupQueued(header, batch.records[a_cell.nextRecord].data(), a_cell.handles);
				a_cell.nextRecord += count;
				a_budget.bytes -= bytes;
				--a_budget.groups;
			}
			// The engine keeps its own copy.
			std::vector<GrassRecord>().swap(batch.records);
		}
		a_cell.batches.clear();
		a_cell.nextBatch = 0;
		a_cell.state = State::kQueued;
		return true;
	}

	FarGrass::Shape* FarGrass::GetShape(RE::BGSGrassManager& a_manager, RE::TESFormID a_grass, std::int32_t a_blockX, std::int32_t a_blockY)
	{
		const auto [entry, added] = _shapes.try_emplace({ a_grass, a_blockX, a_blockY });
		if (!added)
			return entry->second.get();
		const auto* grass = RE::TESForm::GetFormByID<RE::TESGrass>(a_grass);
		if (!grass)
			return nullptr;
		using Flags = RE::TESGrass::GRASS_DATA::Flags;
		const auto has = [&](Flags a_flag) { return (grass->data.flags & std::to_underlying(a_flag)) != 0; };
		RE::GrassParam param{};
		param.geomFilename = grass->GetModel();
		param.grassID = _grassIDs.try_emplace(a_grass, kFarGrassID | static_cast<std::uint32_t>(_grassIDs.size())).first->second;
		param.wavePeriod = grass->data.wavePeriod;
		param.vertexLighting = has(Flags::kVertexLighting);
		param.uniformScaling = has(Flags::kUniformScaling);
		param.fitToSlope = has(Flags::kFitToSlope);
		// The worker holds the model, so this neither waits nor reads a file.
		std::uint64_t key = 0;
		RE::BSFixedString model;
		entry->second.reset(a_manager.LoadGrassType(param, a_blockX, a_blockY, key, model));
		return entry->second.get();
	}

	RE::TESFormID FarGrass::FindForm(std::uint32_t a_grassID) const noexcept
	{
		const auto found = std::ranges::find(_grassIDs, a_grassID, [](const auto& a_entry) { return a_entry.second; });
		return found != _grassIDs.end() ? found->first : a_grassID;
	}

	FarGrass::Cells::iterator FarGrass::Remove(GrassWorker& a_worker, Cells::iterator a_cell) noexcept
	{
		auto& cell = a_cell->second;
		if (cell.state == State::kRequested)
			a_worker.Cancel({ _world, cell.x, cell.y });
		else
			_stats.evictions.fetch_add(1, std::memory_order_relaxed);
		if (cell.handles.size() < cell.shapes.size())
			Shape::RemoveFromGroupAttachQueue(&cell.handles);
		for (std::uint32_t i = 0; i < cell.handles.size(); ++i)
			cell.shapes[i]->RemoveGroup(cell.handles[i]);
		_bytes -= cell.bytes;
		return _cells.erase(a_cell);
	}

	void FarGrass::Clear(GrassWorker& a_worker) noexcept
	{
		for (auto cell = _cells.begin(); cell != _cells.end();)
			cell = Remove(a_worker, cell);
		_finished.clear();
		_engineCells.clear();
		_view.reset();
		RestoreFade();
		_stats.memoryFull.store(false, std::memory_order_relaxed);
		ShowCells(false);
	}

	void FarGrass::Release(RE::BGSGrassManager& a_manager, GrassWorker& a_worker) noexcept
	{
		Clear(a_worker);
		if (_shapes.empty())
			return;
		// Shapes left in the queue would attach to the next worldspace.
		a_manager.ProcessAttachQueue();
		_shapes.clear();
	}
}
