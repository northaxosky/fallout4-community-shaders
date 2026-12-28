#pragma once

#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>

namespace cs::util
{
	// Replaces a_path only after every byte reached a file beside it.
	[[nodiscard]] inline bool WriteFileAtomically(const std::filesystem::path& a_path, std::string_view a_content)
	{
		auto temporary = a_path;
		temporary += L".tmp";
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		file.write(a_content.data(), static_cast<std::streamsize>(a_content.size()));
		// The last bytes reach the disk only here.
		file.close();
		std::error_code ec;
		if (file.good())
			std::filesystem::rename(temporary, a_path, ec);
		const bool replaced = file.good() && !ec;
		if (!replaced)
			std::filesystem::remove(temporary, ec);
		return replaced;
	}
}
