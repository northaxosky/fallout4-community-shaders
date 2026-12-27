#pragma once

#include "RE/T/TESFile.h"
#include "RE/T/TESWorldSpace.h"

#include <cstdint>
#include <unordered_map>

namespace cs::engine
{
	// FO4: read engine-owned cursors at DataLoaded, before terrain streaming.
	class CellReader
	{
	public:
		bool Read(RE::TESWorldSpace* a_world, std::int32_t a_x, std::int32_t a_y,
			RE::TESFormID& a_form, float& a_water, float& a_land);

	private:
		using WorldCells = std::unordered_map<std::uint64_t, std::uint32_t>;
		using FileCells = std::unordered_map<RE::TESFormID, WorldCells>;

		bool Seek(RE::TESFile* a_file, RE::TESWorldSpace* a_world, std::int32_t a_x, std::int32_t a_y);

		std::unordered_map<const RE::TESFile*, FileCells> _cellOffsets;
	};
}
