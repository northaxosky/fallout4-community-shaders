#pragma once

#include "MaterialRegistry.h"

#include "RE/B/BSResource_ID.h"

#include <cstddef>
#include <optional>

namespace RE
{
	class BGSTextureSet;
}

namespace cs::features::true_pbr
{
	struct TextureSetCounts
	{
		std::size_t probed;
		std::size_t associated;
		std::size_t cleared;
		std::size_t decalKeys;
	};

	// Engine IDs of a projected decal's base color, normal and RMAOS handles.
	struct DecalTextureKey
	{
		RE::BSResource::ID base;
		RE::BSResource::ID normal;
		RE::BSResource::ID rmaos;

		[[nodiscard]] bool operator==(const DecalTextureKey&) const noexcept = default;
	};

	[[nodiscard]] bool InstallTextureSetHooks();

	[[nodiscard]] TextureSetCounts TextureSetStats() noexcept;

	// Reads the record name GetTexturesFromMaterial wrote at data load.
	[[nodiscard]] const MaterialRecord* FindTextureSetRecord(const RE::BGSTextureSet& a_set);

	// The entry ID BSTextureDB::Request gives a path; nullopt for an empty path.
	[[nodiscard]] std::optional<RE::BSResource::ID> TextureRequestID(const char* a_path);

	// Null when no PBR texture set owns these decal handles.
	[[nodiscard]] const MaterialRecord* FindDecalRecord(const DecalTextureKey& a_key);
}
