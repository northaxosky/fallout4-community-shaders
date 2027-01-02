#ifndef FO4_LAND_VERTICES_HLSLI
#define FO4_LAND_VERTICES_HLSLI

#include "TerrainBlending/GroundContact.hlsli"

// The engine's 17x17 vertex buffer of the quad this draw belongs to.
namespace FO4LandVertices
{
	ByteAddressBuffer LandVertices : register(t56);

	float4 Unorm4(uint packed)
	{
		return float4(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF, packed >> 24) / 255.0;
	}

	float2 Uv(uint address)
	{
		const uint packed = LandVertices.Load(address + 8);
		return float2(f16tof32(packed), f16tof32(packed >> 16));
	}

	GroundContact::Ground Sample(uint base, float2 local)
	{
		uint2 corners[3];
		float3 share;
		GroundContact::Triangle(local, corners, share);
		GroundContact::Ground ground = (GroundContact::Ground)0;
		[unroll] for (uint i = 0; i < 3; ++i)
		{
			const uint address = base + (corners[i].y * ContactLayout::Side + corners[i].x) * ContactLayout::Stride;
			const uint4 head = LandVertices.Load4(address);
			const uint4 tail = LandVertices.Load4(address + 16);
			const float4 normal = Unorm4(head.w) * 2.0 - 1.0;
			const float4 bitangent = Unorm4(tail.x) * 2.0 - 1.0;
			ground.height += share[i] * f16tof32(head.y);
			ground.uv += share[i] * Uv(address);
			ground.normal += share[i] * normal.xyz;
			ground.tangent += share[i] * float3(f16tof32(head.y >> 16), normal.w, bitangent.w);
			ground.bitangent += share[i] * bitangent.xyz;
			ground.color += share[i] * Unorm4(tail.y).xyz;
			ground.weights += share[i] * Unorm4(tail.z);
		}
		ground.normal = normalize(ground.normal);
		ground.tangent = normalize(ground.tangent);
		ground.bitangent = normalize(ground.bitangent);
		return ground;
	}

	// Land UVs run linearly, so one cell gives their scale.
	float2 UvPerUnit()
	{
		return (Uv((ContactLayout::Side + 1) * ContactLayout::Stride) - Uv(0)) / ContactLayout::CellSize;
	}
}
#endif
