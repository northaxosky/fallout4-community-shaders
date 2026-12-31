#pragma once

#include "Utils/StringCompare.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace cs::materials
{
	// Anchors on the first a_root component ("materials\"); nullopt without one.
	[[nodiscard]] inline std::optional<std::string> CanonicalName(std::string_view a_path, std::string_view a_root)
	{
		auto name = util::ToLowerAscii(a_path);
		std::ranges::replace(name, '/', '\\');
		for (auto at = name.find(a_root); at != std::string::npos; at = name.find(a_root, at + 1)) {
			if (at == 0 || name[at - 1] == '\\')
				return name.substr(at);
		}
		return std::nullopt;
	}
}
