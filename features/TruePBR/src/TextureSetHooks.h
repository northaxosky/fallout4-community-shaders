#pragma once

#include <cstddef>

namespace cs::features::true_pbr
{
	struct TextureSetCounts
	{
		std::size_t probed;
		std::size_t associated;
		std::size_t cleared;
	};

	[[nodiscard]] bool InstallTextureSetHooks();

	[[nodiscard]] TextureSetCounts TextureSetStats() noexcept;
}
