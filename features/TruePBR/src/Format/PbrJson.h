#pragma once

#include "Format/PbrDecoded.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>

// Engine-free: callers hand over the JSON BGSM text and the vanilla values.
namespace cs::features::true_pbr
{
	// nullopt without a TruePBR object; absent keys keep a_vanilla's values.
	[[nodiscard]] std::optional<DecodeResult> DecodeJsonMaterial(std::string_view a_text, const PbrMaterial& a_vanilla) noexcept;

	// Writes what a_edited changed since a_loaded; every other byte stays.
	[[nodiscard]] std::expected<std::string, std::string> EncodeJsonMaterial(std::string_view a_text, const PbrMaterial& a_loaded, const PbrMaterial& a_edited);
}
