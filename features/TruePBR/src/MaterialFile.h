#pragma once

#include "Format/PbrMaterial.h"

#include <expected>
#include <string>

namespace cs::features::true_pbr
{
	// Writes the loose file, creating it when the material comes from an archive.
	[[nodiscard]] std::expected<void, std::string> SaveMaterialFile(const std::string& a_canonicalName, const PbrMaterial& a_loaded, const PbrMaterial& a_edited);
}
