#pragma once

#include "Preset.h"

namespace cs::features::effects
{
	std::optional<std::string> Preprocess(const std::filesystem::path& a_path, const Ini& a_settings, ColorCorrection a_correction, std::string& a_warning);
}
