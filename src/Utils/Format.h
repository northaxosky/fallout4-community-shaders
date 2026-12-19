// string and printing related helpers

#pragma once
#include <string>
#include <string_view>

// FO4: only the helpers F4CS sources call are ported from Skyrim's Utils/Format.
namespace Util
{
	/** Case-insensitive equality for two strings. */
	bool IEquals(std::string_view a, std::string_view b);

	/** @brief ASCII-lowercased copy of the string. */
	std::string ToLower(std::string text);
}  // namespace Util
