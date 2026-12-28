#pragma once

#include <optional>

namespace cs::engine
{
	inline constexpr float kCellSize = 4096.0f;

	// The square of exterior cells the game keeps loaded, in world units.
	struct LoadedCells
	{
		float centerX = 0.0f;
		float centerY = 0.0f;
		float halfSize = 0.0f;

		[[nodiscard]] bool operator==(const LoadedCells&) const noexcept = default;
	};

	// Empty in interiors and before a worldspace loads.
	[[nodiscard]] std::optional<LoadedCells> GetLoadedCells() noexcept;
}
