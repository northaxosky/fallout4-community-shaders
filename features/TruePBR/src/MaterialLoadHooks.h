#pragma once

#include "Format/PbrDecoded.h"
#include "MaterialRegistry.h"

#include <string>

namespace cs::features::true_pbr
{
	[[nodiscard]] bool InstallMaterialLoadHooks();

	// Every carrier's ingest; a failure posts a load notice and returns null.
	const MaterialRecord* IngestDecoded(const std::string& a_name, DecodeResult a_decoded);
}
