#include "TerrainMap.h"

#include "RE/B/BGSTerrainManager.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/N/NiNode.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "TopDownMap.h"

namespace cs::features::grass_optimizations
{
	namespace
	{
		constexpr std::uint32_t kMapSize = 2048;
		constexpr auto kGroup = engine::OpaqueGroup(engine::BatchClass::kLandscape, true);
	}

	void TerrainMap::Update(std::int32_t a_cellX, std::int32_t a_cellY, std::int32_t a_radius)
	{
		auto* root = RE::BGSTerrainManager::GetLandNode();
		_loaded = engine::GetLoadedCells();
		if (!root || !_loaded || !engine::OccluderBatchReady())
			return Release();
		_visible.clear();
		_skipped.store(0, std::memory_order_relaxed);
		Gather(*root);
		_chunks.store(static_cast<std::uint32_t>(_visible.size()), std::memory_order_relaxed);

		// Far cells stay one ring past the radius.
		const Area area{
			.centerX = (static_cast<float>(a_cellX) + 0.5f) * engine::kCellSize,
			.centerY = (static_cast<float>(a_cellY) + 0.5f) * engine::kCellSize,
			.halfSize = (static_cast<float>(a_radius) + 1.5f) * engine::kCellSize
		};
		if (_area == area && _drawn == _visible)
			return;
		_area.reset();
		if (!_map.Ready())
			_map.Create(_device.get(), "GrassOptimizations/TerrainMap", kMapSize);
		_drawn = _visible;
		Draw(area);
		_area = area;
		_redraws.fetch_add(1, std::memory_order_relaxed);
	}

	void TerrainMap::Gather(RE::NiAVObject& a_object)
	{
		if (a_object.GetAppCulled())
			return;
		if (auto* node = a_object.IsNode()) {
			for (const auto& child : node->GetChildren()) {
				if (child)
					Gather(*child);
			}
			return;
		}
		auto* geometry = a_object.IsGeometry();
		const auto* property = geometry ? netimmerse_cast<const RE::BSLightingShaderProperty*>(geometry->properties[1].get()) : nullptr;
		if (!property)
			return;
		// Only positions are read, so no technique bit matters.
		const auto batch = engine::ClassifyBatchable(*property, *geometry, 0);
		if (batch.fallback)
			_skipped.fetch_add(1, std::memory_order_relaxed);
		else
			_visible.push_back({ batch.record, geometry->worldBound });
	}

	void TerrainMap::Draw(const Area& a_area)
	{
		for (const auto slot : _slots)
			_table.Release(slot);
		_slots.clear();
		for (const auto& chunk : _drawn)
			_slots.push_back(_table.Allocate(chunk.record, nullptr, chunk.bound, kGroup));

		const render::annotation::ScopedEvent event{ "GrassOptimizations::TerrainMap" };
		const auto target = _map.Target();
		engine::GetImmediateContext()->ClearDepthStencilView(target.depthView, D3D11_CLEAR_DEPTH, 1.0f, 0);
		auto draw = DrawTopDown(MapSide::kAbove, a_area.centerX, a_area.centerY, a_area.halfSize, kMapSize);
		draw.classes = engine::BatchClassBit(engine::BatchClass::kLandscape);
		draw.depth = target.depthView;
		engine::DrawOccluderBatch(draw, _table, {});
	}

	void TerrainMap::Release() noexcept
	{
		_area.reset();
		_map = {};
	}

	std::optional<TerrainMap::View> TerrainMap::GetView() const noexcept
	{
		if (!_area || !_loaded)
			return std::nullopt;
		return View{ .depth = _map.Target().depthSRV,
			.origin = { _area->centerX - _area->halfSize, _area->centerY - _area->halfSize },
			.texelsPerUnit = static_cast<float>(kMapSize) / (2.0f * _area->halfSize),
			.loaded = *_loaded };
	}
}
