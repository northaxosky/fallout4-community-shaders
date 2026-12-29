#pragma once

#include <charconv>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace RE
{
	class TESForm;
}

namespace cs::engine
{
	// Load-order-portable identity: lowercase "0x<local form ID>~<plugin>".
	inline std::string FormatFormKey(std::uint32_t a_localID, std::string_view a_plugin)
	{
		auto key = std::format("0x{:X}~{}", a_localID, a_plugin);
		for (auto& c : key)
			if (c >= 'A' && c <= 'Z')
				c = static_cast<char>(c + ('a' - 'A'));
		return key;
	}

	// The canonical spelling of a typed key; empty when malformed.
	inline std::string NormalizeFormKey(std::string_view a_text)
	{
		std::uint32_t id = 0;
		const auto separator = a_text.find('~');
		const auto plugin = separator != std::string_view::npos ? a_text.substr(separator + 1) : std::string_view{};
		auto text = a_text.substr(0, separator);
		if (text.starts_with("0x") || text.starts_with("0X"))
			text.remove_prefix(2);
		const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
		if (ec != std::errc{} || end != text.data() + text.size() || id == 0 || id > 0xFFFFFF || plugin.empty())
			return {};
		return FormatFormKey(id, plugin);
	}

	// Empty for null and for forms created at runtime.
	std::string FormKey(const RE::TESForm* a_form);
}
