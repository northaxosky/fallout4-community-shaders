#include "World/LoadedCells.h"

#include "RE/G/GridCellArray.h"
#include "RE/T/TES.h"

namespace cs::engine
{
	std::optional<LoadedCells> GetLoadedCells() noexcept
	{
		const auto* tes = RE::TES::GetSingleton();
		const auto* grid = tes && !tes->interiorCell ? tes->gridCells : nullptr;
		if (!grid)
			return std::nullopt;
		const float halfSize = static_cast<float>(grid->dimension) * 0.5f;
		const float offset = halfSize - static_cast<float>(grid->dimension / 2);
		return LoadedCells{
			.centerX = (static_cast<float>(tes->currentGridX) + offset) * kCellSize,
			.centerY = (static_cast<float>(tes->currentGridY) + offset) * kCellSize,
			.halfSize = halfSize * kCellSize
		};
	}
}
