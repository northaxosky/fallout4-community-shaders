#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cs::materials
{
	// The text the game would load, loose or archived; nullopt when no file exists.
	[[nodiscard]] std::optional<std::expected<std::string, std::string>> ReadMaterialFile(const std::string& a_path);

	// Writes the loose file and its folders.
	[[nodiscard]] std::expected<void, std::string> WriteMaterialFile(const std::filesystem::path& a_path, std::string_view a_text);
}
