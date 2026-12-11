#pragma once

#include "Format/PbrDecoded.h"

#include <optional>
#include <string_view>

// Engine-free: callers hand over the JSON BGSM text and the vanilla values.
namespace cs::features::true_pbr
{
	// nullopt when the text has no TruePBR object. Absent keys keep a_vanilla's values; never throws.
	[[nodiscard]] std::optional<DecodeResult> DecodeJsonMaterial(std::string_view a_text, const PbrMaterial& a_vanilla) noexcept;
}
