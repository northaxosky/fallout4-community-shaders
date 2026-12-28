#pragma once

#include "Render/Occlusion/OccluderBatch.h"

#include <cstdint>

namespace cs::features::grass_optimizations
{
	// Mirrors ObjectMapPS.hlsl and CullCS.hlsl: heights from -32768 to 32768.
	inline constexpr float kMapHeightRange = 65536.0f;

	enum class MapSide : std::uint8_t
	{
		kAbove,  // the highest surface wins; depth falls with height
		kBelow   // the lowest surface wins; depth grows with height
	};

	// Draws a square of the world; texels grow with world x and y.
	[[nodiscard]] inline engine::OccluderDraw DrawTopDown(MapSide a_side, float a_centerX, float a_centerY, float a_halfSize, std::uint32_t a_extent) noexcept
	{
		// x right and y down makes normals up back faces.
		const float scale = 1.0f / a_halfSize;
		const float depth = (a_side == MapSide::kBelow ? 1.0f : -1.0f) / kMapHeightRange;
		return {
			.frustum = {
				.depthAxis = { 0.0f, 0.0f, 1.0f },
				.upAxis = { 0.0f, -1.0f, 0.0f },
				.rightAxis = { 1.0f, 0.0f, 0.0f },
				.origin = { a_centerX, a_centerY, 0.0f },
				.left = -a_halfSize,
				.right = a_halfSize,
				.top = a_halfSize,
				.bottom = -a_halfSize,
				.nearPlane = kMapHeightRange * -0.5f,
				.farPlane = kMapHeightRange * 0.5f },
			.camera = engine::OccluderCamera{ .viewProj = { scale, 0.0f, 0.0f, 0.0f, 0.0f, -scale, 0.0f, 0.0f, 0.0f, 0.0f, depth, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f }, .posAdjust = { a_centerX, a_centerY, 0.0f } },
			.extent = a_extent
		};
	}
}
