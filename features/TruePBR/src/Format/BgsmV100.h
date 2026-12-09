#pragma once

#include "Format/PbrDecoded.h"

#include <cstdint>
#include <optional>
#include <span>

// Engine-free: callers hand over the bytes after Part 1.
namespace cs::features::true_pbr
{
	inline constexpr std::uint32_t kBgsmVersion = 100;

	[[nodiscard]] std::optional<std::uint32_t> ReadBgsmVersion(std::span<const std::uint8_t> a_file);

	[[nodiscard]] DecodeResult DecodePart2(std::span<const std::uint8_t> a_part2);
}
