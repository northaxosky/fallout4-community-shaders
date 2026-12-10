#pragma once

#include <cstddef>

namespace RE
{
	class BGSTextureSet;
}

namespace cs::features::true_pbr
{
	struct MaterialRecord;

	struct TextureSetCounts
	{
		std::size_t probed;
		std::size_t associated;
		std::size_t cleared;
	};

	[[nodiscard]] bool InstallTextureSetHooks();

	[[nodiscard]] TextureSetCounts TextureSetStats() noexcept;

	// Reads the record name GetTexturesFromMaterial wrote at data load.
	[[nodiscard]] const MaterialRecord* FindTextureSetRecord(const RE::BGSTextureSet& a_set);
}
