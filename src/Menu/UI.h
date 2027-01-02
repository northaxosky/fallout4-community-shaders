#pragma once

#include <DearModdingUI/Draw.h>
#include <DearModdingUI/TextInput.h>
#include <DearModdingUI/UI.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace cs::ui
{
	// Pages write `ui::` for the library's kit and for our own rows.
	using namespace dmui::ui;

	// Help for the last piece drawn.
	inline void TooltipText(std::string_view a_text)
	{
		if (const Tooltip tooltip{}; tooltip)
			Text(a_text);
	}

	struct Rgba
	{
		float r{}, g{}, b{}, a{ 1.0f };
	};

	// The library's 0xRRGGBBAA.
	[[nodiscard]] constexpr std::uint32_t Pack(const Rgba& a_color) noexcept
	{
		const auto channel = [](float a_value) { return static_cast<std::uint32_t>(std::clamp(a_value, 0.0f, 1.0f) * 255.0f + 0.5f); };
		return channel(a_color.r) << 24 | channel(a_color.g) << 16 | channel(a_color.b) << 8 | channel(a_color.a);
	}

	// Scales the alpha of a packed color.
	[[nodiscard]] constexpr std::uint32_t Fade(std::uint32_t a_rgba, float a_alpha) noexcept
	{
		return (a_rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(static_cast<float>(a_rgba & 0xFFu) * std::clamp(a_alpha, 0.0f, 1.0f) + 0.5f);
	}

	// Blends two packed colors, alpha included.
	[[nodiscard]] constexpr std::uint32_t Mix(std::uint32_t a_from, std::uint32_t a_to, float a_t) noexcept
	{
		std::uint32_t mixed = 0;
		for (const int shift : { 24, 16, 8, 0 }) {
			const auto from = static_cast<float>(a_from >> shift & 0xFFu), to = static_cast<float>(a_to >> shift & 0xFFu);
			mixed |= static_cast<std::uint32_t>(from + (to - from) * std::clamp(a_t, 0.0f, 1.0f) + 0.5f) << shift;
		}
		return mixed;
	}

	// A choice that owns its text, for lists built at run time.
	template <class T>
	struct Option
	{
		T value{};
		std::string label;
		bool enabled = true;
		std::string tooltip;
	};
}
