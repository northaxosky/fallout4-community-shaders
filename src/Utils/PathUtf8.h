#pragma once

#include "Utils/StringCompare.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace cs::util
{
	[[nodiscard]] inline std::string PathToUtf8(const std::filesystem::path& a_path)
	{
		const auto encoded = a_path.u8string();
		return { encoded.begin(), encoded.end() };
	}

	[[nodiscard]] inline std::filesystem::path PathFromUtf8(std::string_view a_text)
	{
		return std::u8string(a_text.begin(), a_text.end());
	}

	// a_stem has no extension.
	[[nodiscard]] inline bool IsWindowsReservedName(std::string_view a_stem)
	{
		const auto name = ToLowerAscii(a_stem);
		if (std::ranges::contains(std::array<std::string_view, 4>{ "con", "prn", "aux", "nul" }, name))
			return true;
		return name.size() == 4 && (name.starts_with("com") || name.starts_with("lpt")) && name[3] >= '1' && name[3] <= '9';
	}
}
