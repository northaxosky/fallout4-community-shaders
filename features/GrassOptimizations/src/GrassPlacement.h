#pragma once

#include "RE/N/NiPoint3.h"
#include "World/CellReader.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace cs::features::grass_optimizations
{
	// Cells per side of the block that instance positions are relative to.
	inline constexpr std::int32_t kBlockCells = 12;

	// One clump as the engine uploads it: 16 half floats.
	using GrassRecord = std::array<std::uint16_t, 16>;

	// What one grass type puts into one cell.
	struct GrassBatch
	{
		RE::TESFormID grass = 0;
		std::vector<GrassRecord> records;
		// A box around the record origins, padded as the engine pads it.
		RE::NiPoint3 boundCenter;
		RE::NiPoint3 boundExtent;
	};

	// Replaces the engine's time-seeded random, so a cell always grows the same.
	class DensityRandom
	{
	public:
		DensityRandom(RE::TESFormID a_world, std::int32_t a_cellX, std::int32_t a_cellY, std::uint32_t a_quad,
			const RE::NiPoint3& a_corner, RE::TESFormID a_grass) noexcept;

		// 0 to 0x7FFE, the engine's range.
		[[nodiscard]] std::int32_t Next() noexcept;

	private:
		std::uint64_t _state = 0;
	};

	struct GrassType
	{
		RE::TESFormID form = 0;
		std::uint8_t density = 0;
		std::uint8_t minSlope = 0;
		std::uint8_t maxSlope = 0;
		bool fitToSlope = false;
		std::uint32_t waterState = 0;
		float waterDistance = 0.0f;
		float positionRange = 0.0f;
		float heightRange = 0.0f;
		float colorRange = 0.0f;
	};

	struct LandTexture
	{
		std::vector<GrassType> grass;
		// The engine tests only the list's first entry when it ranks layers.
		bool startsWithGrass = false;
	};

	// The forms and settings that placement needs, copied from the game.
	struct GrassForms
	{
		// Form 0 is the default land texture.
		std::unordered_map<RE::TESFormID, LandTexture> textures;
		// Mesh paths, by grass form.
		std::unordered_map<RE::TESFormID, std::string> models;
		float minGrassSize = 0.0f;
		float textureThreshold = 0.0f;
		std::int32_t maxTypesPerTexture = 0;
		// A patch is two steps of land vertices wide.
		std::uint32_t patchStep = 0;
		float patchHalfSize = 0.0f;
	};

	// Main thread. Without grass when the game has no data loaded.
	[[nodiscard]] GrassForms CopyGrassForms();

	struct GrassWorld
	{
		engine::WorldFiles cells;
		// Another worldspace's when this one uses its parent's land.
		engine::WorldFiles land;
		float waterHeight = 0.0f;
		float landHeight = 0.0f;
		bool noLand = false;
	};

	// Opens every worldspace for the calling thread, while forms are stable.
	[[nodiscard]] std::unordered_map<RE::TESFormID, GrassWorld> OpenGrassWorlds();

	// The grass the engine adds when it loads the cell, in the same order.
	[[nodiscard]] std::vector<GrassBatch> PlaceCellGrass(const GrassForms& a_forms, const GrassWorld& a_world,
		engine::CellReader& a_reader, std::int32_t a_cellX, std::int32_t a_cellY);
}
