#pragma once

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
}
