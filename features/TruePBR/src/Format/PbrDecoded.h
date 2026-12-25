#pragma once

#include "Format/PbrMaterial.h"

#include <expected>
#include <string>
#include <vector>

// What every carrier's decoder hands to the shared ingest and swap tail.
namespace cs::features::true_pbr
{
	struct DecodedMaterial
	{
		PbrMaterial material;
		std::vector<std::string> unknown;  // names the decoder skipped
	};

	// The error names what is malformed and where.
	using DecodeResult = std::expected<DecodedMaterial, std::string>;
}
