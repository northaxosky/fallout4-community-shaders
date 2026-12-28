#pragma once

#include "Format/PbrMaterial.h"

#include <expected>
#include <optional>
#include <string>

namespace cs::features::true_pbr
{
	// The text the game would load, loose or archived; nullopt when no file exists.
	[[nodiscard]] std::optional<std::expected<std::string, std::string>> ReadMaterialFile(const std::string& a_path);

	// Writes the loose file, creating it when the material comes from an archive.
	[[nodiscard]] std::expected<void, std::string> SaveMaterialFile(const std::string& a_canonicalName, const PbrMaterial& a_loaded, const PbrMaterial& a_edited);
}
