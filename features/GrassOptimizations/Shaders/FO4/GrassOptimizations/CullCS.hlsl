// SPDX-License-Identifier: GPL-3.0-only

// Copies visible instance records per shape; half 14 takes 1 - fade.

#include "Common/Random.hlsli"
#include "FO4/EngineHeaps.hlsli"

// Mirrors GrassCuller.cpp CullConstants; positions are camera relative.
cbuffer Cull : register(b0)
{
	float4 CameraViewProj[4];
	float4 FrustumPlanes[6];

	float3 EyeOffset;
	float MaxDistance;

	float FadeStart;
	float FadeRange;
	float InvisibleFadeCull;
	float PixelScale;  // pixels a unit covers at clip W 1

	float2 HiZSize;
	float HiZMipCount;
	float ProjectionWLength;

	float OcclusionDepthBias;
	float OcclusionTightness;
	// Perspective depth is NDCDepthAtInfinity + NDCDepthNumerator / w.
	float NDCDepthAtInfinity;
	float NDCDepthNumerator;

	uint HiZEnabled;
	float DeformPadding;
	uint ClippedAddress;
	float FarClumpPixelSize;

	float2 ObjectMapOffset;
	float ObjectMapTexelsPerUnit;
	float ObjectClearance;

	float2 TerrainMapOffset;
	float TerrainMapTexelsPerUnit;
	float TerrainMapTop;  // camera-relative height of depth 0

	float2 LoadedCenter;
	float LoadedHalfSize;
	float EdgeFadeFraction;

	float MinDensity;
	float FullDetailPixelSize;
	float MeshCostBias;
	float CostBiasStartDistance;
};

struct Chunk
{
	uint Heap;
	uint Address;
	uint Count;
	uint Shape;
};

struct Shape
{
	float3 Origin;
	float UniformScale;
	float3 BoundCenter;
	float BoundRadius;
	uint OutputBase;
	float MeshCost;
	float AlphaTestRef;
	// How far the far clump reaches past the bound; negative without one.
	float FarReach;
};

Texture2D<float> HiZ : register(t8);
StructuredBuffer<Chunk> Chunks : register(t9);
StructuredBuffer<Shape> Shapes : register(t10);
// Land to the first surface above it; negative where that is a back face.
Texture2D<float> ObjectMap : register(t11);
// Distant terrain from above; 1 where none is drawn.
Texture2D<float> TerrainMap : register(t12);
RWByteAddressBuffer Args : register(u0);
RWByteAddressBuffer Survivors : register(u1);

// Mirrors GrassCuller.cpp kDispatchWidth.
static const uint kDispatchWidth = 1024;
static const uint kRecordStride = 32;
static const uint kDrawStride = 20;
// The whole mesh's draw, then the far clump's.
static const uint kArgsStride = 2 * kDrawStride;
// Clumps swap at random across this share of the size, so no line shows.
static const float kFarSwapBand = 0.3;
// Mirrors TopDownMap.h.
static const float kMapHeightRange = 65536.0;
// Center and four points at this share of the clump's radius.
static const uint kObjectSamples = 5;
static const float kObjectSampleReach = 0.5;
// A straight edge covers over half of them only when it covers the center.
static const float kCoveredShare = 0.5;
// Clumps reach the minimum density at this radius.
static const float kMinDensityPixels = 2.0;
// Share of the kept clumps that is fading out.
static const float kDensityFadeBand = 0.15;

groupshared uint SurvivorCount;
groupshared uint SurvivorBase;
groupshared uint FarCount;
groupshared uint FarBase;
groupshared uint ClippedCount;

// Invalid clip W must not occlude grass.
float HiZViewDepth(float ndcDepth)
{
	const float w = NDCDepthNumerator / (ndcDepth - NDCDepthAtInfinity);
	return w > 0.0 ? w : 3.402823466e+38;
}

bool OccludedSphere(float4 clipC, float radius)
{
	const float minW = clipC.w - radius * ProjectionWLength;

	// Keep camera-plane intersections visible.
	if (minW <= 1e-4)
		return false;

	const float3 ndc = clipC.xyz / clipC.w;
	// Bound projected extents by the gradient and the nearest positive W.
	const float gradientX = length(CameraViewProj[0].xyz - ndc.x * CameraViewProj[3].xyz);
	const float gradientY = length(CameraViewProj[1].xyz - ndc.y * CameraViewProj[3].xyz);
	const float gradientZ = length(CameraViewProj[2].xyz - ndc.z * CameraViewProj[3].xyz);

	const float3 extent = (radius / minW) * float3(gradientX, gradientY, gradientZ);
	const float3 ndcLo = ndc - extent - 1e-5;
	const float3 ndcHi = ndc + extent + 1e-5;

	[branch] if (ndcLo.z <= 0.0) return false;

	const float2 tcLo = saturate(float2(ndcLo.x, -ndcHi.y) * 0.5 + 0.5) * HiZSize;
	const float2 tcHi = saturate(float2(ndcHi.x, -ndcLo.y) * 0.5 + 0.5) * HiZSize;

	// This mip covers the footprint with at most 2x2 texels.
	const float wantLevel = ceil(log2(max(max(tcHi.x - tcLo.x, tcHi.y - tcLo.y), 1.0)));

	[branch] if (wantLevel > HiZMipCount - 1.0) return false;

	const float scale = exp2(wantLevel);
	const int level = (int)wantLevel;
	const int2 dimL = max(int2(ceil(HiZSize / scale)), int2(1, 1));
	const int2 lo = clamp(int2(floor(tcLo / scale)), int2(0, 0), dimL - 1);
	const int2 hi = clamp(int2(floor(tcHi / scale)), int2(0, 0), dimL - 1);
	const float tileMax = max(max(HiZ.Load(int3(lo, level)), HiZ.Load(int3(hi.x, lo.y, level))),
		max(HiZ.Load(int3(lo.x, hi.y, level)), HiZ.Load(int3(hi, level))));

	// View-space bias stays proportional to occluder depth.
	if (minW > HiZViewDepth(tileMax) * (1.0 + OcclusionDepthBias))
		return true;

	// Refining by two mips covers at most 5x5 texels.
	[branch] if (wantLevel < 2.0 || NDCDepthNumerator >= 0.0) return false;

	// Compare in NDC to avoid a division for each texel.
	const float ndcLimit = NDCDepthAtInfinity + NDCDepthNumerator * (1.0 + OcclusionDepthBias) / minW;
	const int fineLevel = level - 2;
	const float fineScale = scale * 0.25;

	const int2 dimF = max(int2(ceil(HiZSize / fineScale)), int2(1, 1));
	const int2 fineLo = clamp(int2(floor(tcLo / fineScale)), int2(0, 0), dimF - 1);
	const int2 fineHi = clamp(int2(floor(tcHi / fineScale)), int2(0, 0), dimF - 1);

	[loop] for (int y = fineLo.y; y <= fineHi.y; ++y)
	{
		[loop] for (int x = fineLo.x; x <= fineHi.x; ++x)
		{
			if (HiZ.Load(int3(x, y, fineLevel)) >= ndcLimit)
				return false;
		}
	}

	return true;
}

bool InsideObject(float2 center, float radius)
{
	static const float2 offsets[kObjectSamples] = { float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1) };
	// An unbound map has no texels, so nothing is inside.
	uint2 size;
	ObjectMap.GetDimensions(size.x, size.y);

	uint covered = 0;
	[unroll] for (uint i = 0; i < kObjectSamples; ++i)
	{
		const float2 position = center + offsets[i] * (radius * kObjectSampleReach);
		const int2 texel = int2(floor(position * ObjectMapTexelsPerUnit + ObjectMapOffset));
		// Back faces are negative, so the clearance takes them at any height.
		if (all(texel >= 0) && all(texel < int2(size)) && ObjectMap.Load(int3(texel, 0)) < ObjectClearance)
			++covered;
	}
	return covered > kObjectSamples * kCoveredShare;
}

// Height of the terrain the game draws at a place outside the loaded cells.
bool DistantHeight(float2 position, out float height)
{
	height = 0.0;
	if (all(abs(position - LoadedCenter) < LoadedHalfSize))
		return false;
	uint2 size;
	TerrainMap.GetDimensions(size.x, size.y);
	const float2 texel = position * TerrainMapTexelsPerUnit + TerrainMapOffset - 0.5;
	const int2 corner = int2(floor(texel));
	if (any(corner < 0) || any(corner + 1 >= int2(size)))
		return false;
	const float4 depths = float4(TerrainMap.Load(int3(corner, 0)), TerrainMap.Load(int3(corner, 0), int2(1, 0)),
		TerrainMap.Load(int3(corner, 0), int2(0, 1)), TerrainMap.Load(int3(corner, 0), int2(1, 1)));
	if (any(depths >= 1.0))
		return false;
	const float2 weight = texel - corner;
	const float2 rows = lerp(depths.xz, depths.yw, weight.x);
	height = TerrainMapTop - lerp(rows.x, rows.y, weight.y) * kMapHeightRange;
	return true;
}

// Share of a clump that thinning keeps; 0 removes it.
float DensityFade(float pixels, float pixelScale, float random)
{
	const float full = FullDetailPixelSize * pixelScale;
	if (pixels >= full)
		return 1.0;
	const float least = kMinDensityPixels * pixelScale;
	const float keep = lerp(1.0, MinDensity, saturate((full - pixels) / max(full - least, 1e-4)));
	return saturate((keep * (1.0 + kDensityFadeBand) - random) / max(keep * kDensityFadeBand, 1e-4));
}

bool IsVisible(Shape shape, uint4 lo, uint4 hi, float2 random, out float fade, out bool isFar)
{
	fade = 0.0;
	isFar = false;
	// FO4: sixteen halves; 0-2 origin, 4-12 rotation rows, 13 random scale.
	const float3 origin = f16tof32(uint3(lo.x, lo.x >> 16, lo.y)) + shape.Origin;
	const float3 row0 = f16tof32(uint3(lo.z, lo.z >> 16, lo.w));
	const float3 row1 = f16tof32(uint3(hi.x, hi.x >> 16, hi.y));
	const float3 row2 = f16tof32(uint3(hi.z, lo.w >> 16, hi.y >> 16));
	const float variance = f16tof32(hi.z >> 16);

	const float range = distance(origin, EyeOffset);
	const float costBias = MeshCostBias * saturate((range - CostBiasStartDistance) / max(CostBiasStartDistance, 1e-4));
	const float maxDistance = MaxDistance * lerp(1.0, rcp(shape.MeshCost), costBias);
	if (range > maxDistance)
		return false;

	const float3 scale = variance * float3(shape.UniformScale, shape.UniformScale, 1.0) + 1.0;
	const float3 local = scale * shape.BoundCenter;
	const float3 center = origin + float3(dot(row0, local), dot(row1, local), dot(row2, local));
	const float maxScale = max(abs(scale.x), abs(scale.z));
	const float radius = shape.BoundRadius * maxScale;
	const float4 clip = float4(
		dot(CameraViewProj[0], float4(center, 1.0)),
		dot(CameraViewProj[1], float4(center, 1.0)),
		dot(CameraViewProj[2], float4(center, 1.0)),
		dot(CameraViewProj[3], float4(center, 1.0)));
	const float pixels = radius * PixelScale / max(clip.w, 1e-4);
	isFar = shape.FarReach >= 0.0 && pixels < FarClumpPixelSize * (1.0 + kFarSwapBand * (random.y - 0.5));
	const float drawnRadius = isFar ? radius + shape.FarReach * maxScale : radius;
	// Wind and collision move blades past the mesh bound.
	const float reach = drawnRadius + DeformPadding;

	[unroll] for (uint plane = 0; plane < 6; ++plane)
	{
		if (dot(FrustumPlanes[plane].xyz, center) + FrustumPlanes[plane].w < -reach)
			return false;
	}

	fade = DensityFade(pixels, lerp(1.0, shape.MeshCost, costBias), random.x);
	// The vertex shader multiplies its own fade in, so only the rest is stored.
	const float edgeFade = saturate((maxDistance - range) / max(maxDistance * EdgeFadeFraction, 1e-4));
	fade *= saturate(edgeFade / max(1.0 - saturate((range - FadeStart) / FadeRange), 1e-4));

	// Its fade follows the distance from the camera origin.
	const float nearest = length(center) - reach;
	const float brightest = fade * (1.0 - saturate((nearest - FadeStart) / FadeRange));
	if (brightest <= InvisibleFadeCull || brightest < shape.AlphaTestRef)
		return false;

	[branch] if (InsideObject(center.xy, radius))
	{
		InterlockedAdd(ClippedCount, 1);
		return false;
	}

	[branch] if (HiZEnabled != 0)
	{
		if (OccludedSphere(clip, drawnRadius * OcclusionTightness))
			return false;
	}
	return true;
}

[numthreads(64, 1, 1)] void main(uint3 group : SV_GroupID, uint index : SV_GroupIndex) {
	const Chunk chunk = Chunks[group.y * kDispatchWidth + group.x];
	if (index == 0) {
		SurvivorCount = 0;
		FarCount = 0;
		ClippedCount = 0;
	}
	GroupMemoryBarrierWithGroupSync();

	uint4 lo = 0;
	uint4 hi = 0;
	uint slot = 0;
	bool survives = false;
	bool isFar = false;
	if (index < chunk.Count) {
		const uint address = chunk.Address + index * kRecordStride;
		lo = HeapLoad4(chunk.Heap, address);
		hi = HeapLoad4(chunk.Heap, address + 16);
		// Record bits stay put, so camera motion cannot change which clumps survive.
		const uint2 bits = Random::pcg2d(lo.xy ^ lo.zw);
		const float2 random = float2(Random::BitsToFloat(bits.x), Random::BitsToFloat(bits.y));
		const float3 origin = Shapes[chunk.Shape].Origin;
		float height;
		if (DistantHeight(f16tof32(uint2(lo.x, lo.x >> 16)) + origin.xy, height))
			lo.y = (lo.y & 0xFFFF0000) | f32tof16(height - origin.z);
		float fade;
		survives = IsVisible(Shapes[chunk.Shape], lo, hi, random, fade, isFar);
		hi.w = f32tof16(1.0 - fade);
		if (survives && isFar)
			InterlockedAdd(FarCount, 1, slot);
		else if (survives)
			InterlockedAdd(SurvivorCount, 1, slot);
	}
	GroupMemoryBarrierWithGroupSync();

	// One reservation per thread group, in the draw's instance count.
	if (index == 0 && SurvivorCount > 0) {
		uint base;
		Args.InterlockedAdd(chunk.Shape * kArgsStride + 4, SurvivorCount, base);
		SurvivorBase = base;
	}
	if (index == 0 && FarCount > 0) {
		const uint args = chunk.Shape * kArgsStride + kDrawStride;
		uint end;
		Args.InterlockedAdd(args + 4, FarCount);
		Args.InterlockedAdd(args + 16, 0u - FarCount, end);
		FarBase = end - FarCount;
	}
	if (index == 0 && ClippedCount > 0)
		Args.InterlockedAdd(ClippedAddress, ClippedCount);
	GroupMemoryBarrierWithGroupSync();

	if (survives) {
		const uint output = ((isFar ? FarBase : Shapes[chunk.Shape].OutputBase + SurvivorBase) + slot) * kRecordStride;
		Survivors.Store4(output, lo);
		Survivors.Store4(output + 16, hi);
	}
}
