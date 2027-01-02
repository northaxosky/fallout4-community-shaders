#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace cs::util
{
	[[nodiscard]] inline std::string ToLowerAscii(std::string_view a_value)
	{
		std::string lowered(a_value);
		for (auto& c : lowered)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return lowered;
	}

	// ASCII case-insensitive equality, as the engine compares editor IDs and names.
	[[nodiscard]] inline bool EqualsIgnoreCase(std::string_view a_lhs, std::string_view a_rhs) noexcept
	{
		if (a_lhs.size() != a_rhs.size())
			return false;
		for (std::size_t i = 0; i < a_lhs.size(); ++i) {
			if (std::tolower(static_cast<unsigned char>(a_lhs[i])) != std::tolower(static_cast<unsigned char>(a_rhs[i])))
				return false;
		}
		return true;
	}

	// Whether a_text holds a_search, ignoring ASCII case.
	[[nodiscard]] inline bool ContainsIgnoreCase(std::string_view a_text, std::string_view a_search)
	{
		return ToLowerAscii(a_text).contains(ToLowerAscii(a_search));
	}
}
