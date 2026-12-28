#pragma once

#include <DirectXMath.h>

#include <cstdint>
#include <vector>

namespace cs::features::grass_optimizations
{
	struct ClumpVertex
	{
		DirectX::XMFLOAT3 position;
		DirectX::XMFLOAT2 uv;
		// Index of the source vertex that supplies every other attribute.
		std::uint32_t source;
	};

	struct ClumpMesh
	{
		std::vector<ClumpVertex> vertices;
		std::vector<std::uint16_t> indices;
	};

	struct ClumpTexture
	{
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		// Row-major R8G8B8A8.
		std::vector<std::uint8_t> texels;
		// Texels below this alpha are cut out.
		float alphaRef = 0.0f;
	};

	// The few cards that best match the clump; empty when it should stay whole.
	[[nodiscard]] ClumpMesh SimplifyClump(const ClumpMesh& a_clump, const ClumpTexture& a_texture);
}
