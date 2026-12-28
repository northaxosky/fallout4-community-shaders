// SPDX-License-Identifier: GPL-3.0-only

// Culls the scene for one draw and appends the survivors' chunks.

cbuffer Cull : register(b0)
{
	float4 Origin;
	float4 DepthAxis;
	float4 UpAxis;
	float4 RightAxis;
	float4 Extents;  // left, right, top, bottom
	float4 Range;    // near, far, grid cut, smallest radius
	uint4 Counts;    // slots, class mask
}

// Mirrors OccluderRecordTable.h BatchCullEntry.
struct Entry
{
	float4 Sphere;
	uint Packed;  // group | chunks << 12; 0 is a free slot
};

static const uint kChunkIndices = 192;
static const uint kGroupBits = 12;
// Mirrors OccluderBatch.h: groups 0-5 are opaque by class and sides.
static const uint kOpaqueGroups = 6;
static const uint kAlphaClass = 3;
// Per-class survivor counts lead; one draw-argument record per group follows.
static const uint kArgsStride = 16;

StructuredBuffer<Entry> Entries : register(t0);
StructuredBuffer<uint> GroupBase : register(t1);
RWByteAddressBuffer Args : register(u0);
RWStructuredBuffer<uint2> Chunks : register(u1);

// OrthoFrustum.h SphereOutsideLoose: the culler's planes with 1.01x + 1 slack.
bool SphereOutside(float3 center, float radius)
{
	float3 offset = center - Origin.xyz;
	float depth = dot(DepthAxis.xyz, offset);
	float right = dot(RightAxis.xyz, offset);
	float up = dot(UpAxis.xyz, offset);
	float r = radius * 1.01 + 1.0;
	return depth + r < Range.x || depth - r > Range.y ||
	       right + r < Extents.x || right - r > Extents.y ||
	       up + r < Extents.w || up - r > Extents.z;
}

[numthreads(64, 1, 1)] void main(uint slot : SV_DispatchThreadID) {
	if (slot >= Counts.x)
		return;
	Entry entry = Entries[slot];
	uint chunks = entry.Packed >> kGroupBits;
	uint group = entry.Packed & ((1u << kGroupBits) - 1);
	uint batchClass = group < kOpaqueGroups ? group >> 1 : kAlphaClass;
	if (chunks == 0 || !((Counts.y >> batchClass) & 1))
		return;
	// The scene holds leaves for its loosest consumer; each draw cuts its own.
	if (!(entry.Sphere.w > Range.w))
		return;
	// Only occluders above a probe lie on its ray to the sky
	if (entry.Sphere.z + entry.Sphere.w < Range.z || SphereOutside(entry.Sphere.xyz, entry.Sphere.w))
		return;

	uint first;
	Args.InterlockedAdd((group + 1) * kArgsStride + 4, chunks, first);
	uint ignored;
	Args.InterlockedAdd(batchClass * 4, 1, ignored);
	uint base = GroupBase[group] + first;
	for (uint i = 0; i < chunks; ++i)
		Chunks[base + i] = uint2(slot, i * kChunkIndices);
}
