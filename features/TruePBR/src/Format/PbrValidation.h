#pragma once

#include "Format/PbrMaterial.h"

#include <string>
#include <vector>

namespace cs::features::true_pbr
{
	struct Validation
	{
		std::vector<std::string> errors;
		std::vector<std::string> warnings;
	};

	// Applies upstream's clamps and switch order; errors bar publishing.
	[[nodiscard]] Validation Normalize(PbrMaterial& a_material);
}
