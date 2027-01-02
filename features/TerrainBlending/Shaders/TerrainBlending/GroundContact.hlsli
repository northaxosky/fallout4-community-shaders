#ifndef GROUND_CONTACT_HLSLI
#define GROUND_CONTACT_HLSLI

#include "Common/Math.hlsli"
#include "Common/Random.hlsli"
#include "TerrainBlending/ContactLayout.h"

// Lighting.hlsl EM_TERRAIN_VT_OBJECTS, on the land's own mesh and textures.
namespace GroundContact
{
	// A face whose object ends below this height keeps most of itself.
	static const float LowObject = 14.0;
	// The rise over the ground, per unit across, that takes the full band.
	static const float FullRise = 0.2;
	static const float FadeStart = 1536.0;

	// Set once per pixel; the layer samples read them.
	static float2 UvDx = 0.0;
	static float2 UvDy = 0.0;

	struct Ground
	{
		float height;
		float2 uv;
		float3 normal;
		float3 tangent;
		float3 bitangent;
		float3 color;
		float4 weights;
	};

	// The land's triangle under a point; its diagonals alternate per cell.
	void Triangle(float2 local, out uint2 corners[3], out float3 share)
	{
		const float2 grid = clamp(local / ContactLayout::CellSize, 0.0, ContactLayout::QuadCells);
		const float2 cell = min(floor(grid), ContactLayout::QuadCells - 1.0);
		const float2 f = grid - cell;
		const uint2 origin = uint2(cell);
		[flatten] if (((origin.x ^ origin.y) & 1) != 0)
		{
			const bool lower = f.x + f.y < 1.0;
			corners[0] = origin + (lower ? uint2(0, 0) : uint2(1, 1));
			corners[1] = origin + uint2(1, 0);
			corners[2] = origin + uint2(0, 1);
			share = lower ? float3(1.0 - f.x - f.y, f.x, f.y) : float3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x);
		}
		else
		{
			const bool lower = f.x > f.y;
			corners[0] = origin;
			corners[1] = origin + (lower ? uint2(1, 0) : uint2(0, 1));
			corners[2] = origin + uint2(1, 1);
			share = lower ? float3(1.0 - f.x, f.x - f.y, f.y) : float3(1.0 - f.y, f.y - f.x, f.x);
		}
	}

	// From 0 for level to 1 for upright.
	float Tilt(float up)
	{
		return acos(saturate(up)) / Math::HALF_PI;
	}

	// The middle half of an 8 bit channel holds the tilt.
	float EncodeMark(float up)
	{
		return 0.25 + 0.5 * Tilt(up);
	}

	float DecodeMark(float mark)
	{
		return saturate(mark * 2.0 - 0.5);
	}

	bool IsMarked(float mark)
	{
		return abs(mark - 0.5) < 0.255;
	}

	// Which way a face leans, for a channel beside the tilt.
	float EncodeLean(float2 direction)
	{
		return atan2(direction.y, direction.x) / Math::TAU + 0.5;
	}

	float2 DecodeLean(float lean)
	{
		float2 direction;
		sincos((lean - 0.5) * Math::TAU, direction.y, direction.x);
		return direction;
	}

	// The mesh's own tilt keeps flat triangles from showing in the blend.
	float3 SmoothNormal(float tilt, float2 direction)
	{
		float2 lean;
		sincos(tilt * Math::HALF_PI, lean.x, lean.y);
		return float3(direction * (lean.x / max(length(direction), 1e-4)), lean.y);
	}

	// Steep faces sample the ground unfolded about the contact line.
	float2 Fold(float3 surfaceNormal)
	{
		return -surfaceNormal.xy / (1.0 + saturate(surfaceNormal.z));
	}

	// The ground's frame turned onto a face, as the unfolded texture lies on it.
	float3x3 FaceFrame(Ground ground, float3 surfaceNormal)
	{
		const float3 halfway = normalize(ground.normal + surfaceNormal);
		return float3x3(reflect(ground.tangent, halfway), reflect(ground.bitangent, halfway), surfaceNormal);
	}

	// The ground's share of a surface a height above it.
	float Blend(float2 worldXY, float height, bool low, float3 smoothNormal, float3 groundNormal, float viewDistance)
	{
		// Height over rise is the way across to the contact; a parallel face has none.
		const float rise = length(smoothNormal.xy / max(smoothNormal.z, 0.05) - groundNormal.xy / groundNormal.z);
		const float band = max(ContactLayout::Band * min(low ? 0.25 : 1.0, rise / FullRise), 1e-3);
		const float edgeNoise = Random::ValueNoise2D(worldXY / 24.0) * 0.67 + Random::ValueNoise2D(worldXY / 6.0) * 0.33;
		const float aboveGround = height - (edgeNoise - 0.5) * band;
		return (1.0 - smoothstep(0.0, band, aboveGround)) * (1.0 - smoothstep(FadeStart, ContactLayout::FadeEnd, viewDistance));
	}
}
#endif
