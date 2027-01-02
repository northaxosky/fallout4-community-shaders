#pragma once

#include <array>
#include <charconv>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace cs::util
{
	using Rgb = std::array<std::uint8_t, 3>;

	// "#RRGGBB", the saved form of a color.
	[[nodiscard]] inline std::string FormatHexColor(const Rgb& a_color)
	{
		return std::format("#{:02X}{:02X}{:02X}", a_color[0], a_color[1], a_color[2]);
	}

	// Either case, with or without the "#".
	[[nodiscard]] inline std::optional<Rgb> ParseHexColor(std::string_view a_text) noexcept
	{
		if (a_text.starts_with('#'))
			a_text.remove_prefix(1);
		if (a_text.size() != 6)
			return std::nullopt;
		std::uint32_t packed = 0;
		const auto* end = a_text.data() + a_text.size();
		if (const auto [stop, error] = std::from_chars(a_text.data(), end, packed, 16); error != std::errc{} || stop != end)
			return std::nullopt;
		return Rgb{ static_cast<std::uint8_t>(packed >> 16), static_cast<std::uint8_t>(packed >> 8), static_cast<std::uint8_t>(packed) };
	}

	// 0xRRGGBBAA, the menu library's form of a color.
	[[nodiscard]] constexpr std::uint32_t PackRgba(const Rgb& a_color, std::uint8_t a_alpha = 0xFF) noexcept
	{
		return std::uint32_t{ a_color[0] } << 24 | std::uint32_t{ a_color[1] } << 16 | std::uint32_t{ a_color[2] } << 8 | a_alpha;
	}

	[[nodiscard]] constexpr Rgb UnpackRgb(std::uint32_t a_rgba) noexcept
	{
		return { static_cast<std::uint8_t>(a_rgba >> 24), static_cast<std::uint8_t>(a_rgba >> 16), static_cast<std::uint8_t>(a_rgba >> 8) };
	}
}
