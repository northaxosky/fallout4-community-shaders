#pragma once

#include "Render/Occlusion/OccluderRecordTable.h"
#include "Render/Occlusion/PrecipitationOcclusion.h"
#include "World/LoadedCells.h"

#include <DirectXMath.h>
#include <d3d11.h>

#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

#include <winrt/base.h>

namespace cs::features::grass_optimizations
{
	// Top-down height of the drawn distant terrain. Render thread.
	class TerrainMap
	{
	public:
		struct View
		{
			// D16 seen from above; 1 where no distant terrain is drawn.
			ID3D11ShaderResourceView* depth = nullptr;
			// World position of texel (0, 0); texels grow with world x and y.
			DirectX::XMFLOAT2 origin{};
			float texelsPerUnit = 0.0f;
			// The game draws the full land here.
			engine::LoadedCells loaded;
		};

		void Create(ID3D11Device* a_device) { _device.copy_from(a_device); }
		// Each frame; redraws only when the terrain or the area changes.
		void Update(std::int32_t a_cellX, std::int32_t a_cellY, std::int32_t a_radius);
		// Safe to repeat.
		void Release() noexcept;
		// Empty until the terrain has been drawn.
		[[nodiscard]] std::optional<View> GetView() const noexcept;

		// Any thread.
		[[nodiscard]] std::uint64_t Redraws() const noexcept { return _redraws.load(std::memory_order_relaxed); }
		[[nodiscard]] std::uint32_t Chunks() const noexcept { return _chunks.load(std::memory_order_relaxed); }
		// Terrain the batched draw cannot read; grass keeps the land height.
		[[nodiscard]] std::uint32_t Skipped() const noexcept { return _skipped.load(std::memory_order_relaxed); }

	private:
		struct Chunk
		{
			engine::BatchRecord record;
			RE::NiBound bound;

			// The record holds the transform, so the bound follows it.
			[[nodiscard]] bool operator==(const Chunk& a_other) const noexcept { return record == a_other.record; }
		};

		struct Area
		{
			float centerX = 0.0f;
			float centerY = 0.0f;
			float halfSize = 0.0f;

			[[nodiscard]] bool operator==(const Area&) const noexcept = default;
		};

		void Gather(RE::NiAVObject& a_object);
		void Draw(const Area& a_area);

		winrt::com_ptr<ID3D11Device> _device;
		engine::OcclusionDepthMap _map;
		engine::OccluderRecordTable _table;
		std::vector<std::uint32_t> _slots;
		std::vector<Chunk> _visible;
		std::vector<Chunk> _drawn;
		std::optional<Area> _area;
		std::optional<engine::LoadedCells> _loaded;

		std::atomic<std::uint64_t> _redraws{ 0 };
		std::atomic<std::uint32_t> _chunks{ 0 };
		std::atomic<std::uint32_t> _skipped{ 0 };
	};
}
