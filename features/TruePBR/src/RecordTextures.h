#pragma once

#include "MaterialRegistry.h"
#include "Render/PrepassLane.h"

#include "RE/N/NiPointer.h"
#include "RE/N/NiTexture.h"

#include <array>

namespace RE
{
	class BGSTextureSet;
}

namespace cs::features::true_pbr
{
	// Indexed by engine::PrepassRecordTexture; null where there is none.
	using RecordTextureSet = std::array<RE::NiPointer<RE::NiTexture>, static_cast<std::size_t>(engine::PrepassRecordTexture::kCount)>;

	// Null where the file is missing or failed; warns once per record.
	[[nodiscard]] RE::NiPointer<RE::NiTexture> RequestRecordTexture(const MaterialRecord& a_record, PbrTexture a_source, bool a_srgb);
	[[nodiscard]] RecordTextureSet RequestRecordTextures(const MaterialRecord& a_record);
	// The record a land layer renders with; null keeps the layer vanilla.
	[[nodiscard]] const MaterialRecord* FindLandscapeRecord(const RE::BGSTextureSet& a_set, RE::NiPointer<RE::NiTexture>& a_rmaos);
}
