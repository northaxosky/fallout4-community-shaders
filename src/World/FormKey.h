#pragma once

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
	// Empty for null or runtime-created forms.
	std::string FormKey(const RE::TESForm* a_form);
	// "EditorID (key)", or the key alone when the editor ID is unknown.
	std::string DescribeForm(const RE::TESForm* a_form);
}
