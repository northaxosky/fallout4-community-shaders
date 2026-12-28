#pragma once

#include "RE/T/TESFile.h"
#include "RE/T/TESWorldSpace.h"

#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cs::engine
{
	// Map key of a cell's coordinates.
	[[nodiscard]] constexpr std::uint64_t CellKey(std::int32_t a_x, std::int32_t a_y) noexcept
	{
		return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_x)) << 32) | static_cast<std::uint32_t>(a_y);
	}

	// A worldspace's plugins in load order, opened for the calling thread.
	struct WorldFiles
	{
		RE::TESFormID world = 0;
		std::vector<RE::TESFile*> files;
	};

	[[nodiscard]] WorldFiles OpenWorldFiles(const RE::TESWorldSpace& a_world);

	// The parts of a CELL record that decide where grass grows.
	struct CellRecord
	{
		bool hasWater = false;
		float waterHeight = FLT_MAX;  // FLT_MAX: the worldspace's default
		std::uint8_t hiddenQuads = 0;
	};

	// Vertices of a cell's land per side; its four quads share an edge.
	inline constexpr std::uint32_t kLandCellSide = 33;
	inline constexpr std::uint32_t kLandQuadSide = 17;
	inline constexpr std::size_t kLandCellVertices = kLandCellSide * kLandCellSide;
	inline constexpr std::size_t kLandQuadVertices = kLandQuadSide * kLandQuadSide;
	inline constexpr std::size_t kLandQuadLayers = 12;

	// The cell vertex under vertex a_vertex of quad a_quad.
	[[nodiscard]] constexpr std::size_t LandCellVertex(std::size_t a_quad, std::size_t a_vertex) noexcept
	{
		const auto x = (a_quad % 2) * (kLandQuadSide - 1) + a_vertex % kLandQuadSide;
		const auto y = (a_quad / 2) * (kLandQuadSide - 1) + a_vertex / kLandQuadSide;
		return y * kLandCellSide + x;
	}

	using LandLayerWeights = std::array<std::uint8_t, kLandQuadLayers>;

	[[nodiscard]] inline std::uint8_t ToLandWeight(float a_opacity) noexcept
	{
		return a_opacity > 0.0f ? static_cast<std::uint8_t>(static_cast<std::int32_t>(a_opacity * 255.0f)) : 0;
	}

	struct LandQuad
	{
		std::optional<RE::TESFormID> base;
		// Form 0 is the default land texture.
		std::array<std::optional<RE::TESFormID>, kLandQuadLayers> layers;
		std::array<LandLayerWeights, kLandQuadVertices> weights{};
	};

	// A LAND record, decoded as the engine decodes it.
	struct LandRecord
	{
		std::array<float, kLandCellVertices> heights;
		std::array<std::array<std::int8_t, 3>, kLandCellVertices> normals;
		std::array<std::array<std::uint8_t, 3>, kLandCellVertices> colors;
		std::array<LandQuad, 4> quads;
		// The engine then rebuilds the layers.
		bool brokenLayers = false;
	};

	// Reads exterior cells from the plugins, loaded or not.
	class CellReader
	{
	public:
		// FO4: read engine-owned cursors at DataLoaded, before terrain streaming.
		bool Read(RE::TESWorldSpace* a_world, std::int32_t a_x, std::int32_t a_y,
			RE::TESFormID& a_form, float& a_water, float& a_land);

		[[nodiscard]] std::optional<CellRecord> ReadCell(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y);
		// False without a LAND record. a_defaultHeight stands in for heights.
		[[nodiscard]] bool ReadLand(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y, float a_defaultHeight, LandRecord& a_land);
		// Whether any plugin places a reference in the cell.
		[[nodiscard]] bool HasReferences(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y);

	private:
		using WorldCells = std::unordered_map<std::uint64_t, std::uint32_t>;
		using FileCells = std::unordered_map<RE::TESFormID, WorldCells>;

		bool Seek(RE::TESFile* a_file, RE::TESFormID a_world, std::int32_t a_x, std::int32_t a_y);
		// The winning record's file with its cursor on the record, or null.
		RE::TESFile* SeekCell(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y);
		RE::TESFile* SeekLand(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y);

		std::unordered_map<const RE::TESFile*, FileCells> _cellOffsets;
	};
}
