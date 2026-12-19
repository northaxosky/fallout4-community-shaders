#pragma once

#include <filesystem>

namespace DirectX
{
	class ScratchImage;
}

namespace cs::util
{
	// Read numeric RGBA values without applying a display colour transform.
	[[nodiscard]] DirectX::ScratchImage DecodeBitmap(const std::filesystem::path& a_path, unsigned a_limit = 16384);
}
