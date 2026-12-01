// SPDX-License-Identifier: GPL-3.0-only

// Culls the scene for one capture and appends the survivors' chunks.

cbuffer Cull : register(b0)
{
	float4 Origin;
	float4 DepthAxis;
	float4 UpAxis;
	float4 RightAxis;
	float4 Extents;  // left, right, top, bottom
	float4 Range;    // near, far, grid bottom
	uint4 Counts;    // slots, class mask
	uint4 GroupBase;
}

// Mirrors OccluderRecordTable.h BatchCullEntry.
struct Entry
{
	float4 Sphere;
	uint Packed;  // group | chunks << 2; 0 is a free slot
};

static const uint kChunkIndices = 192;
static const uint kArgsStride = 16;
// Per-class survivor counts follow the four draw-argument records.
static const uint kSurvivorsOffset = 64;

StructuredBuffer<Entry> Entries : register(t0);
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
	uint chunks = entry.Packed >> 2;
	uint group = entry.Packed & 3;
	if (chunks == 0 || !((Counts.y >> (group >> 1)) & 1))
		return;
	// Only occluders above a probe lie on its ray to the sky
	if (entry.Sphere.z + entry.Sphere.w < Range.z || SphereOutside(entry.Sphere.xyz, entry.Sphere.w))
		return;

	uint first;
	Args.InterlockedAdd(group * kArgsStride + 4, chunks, first);
	uint ignored;
	Args.InterlockedAdd(kSurvivorsOffset + (group >> 1) * 4, 1, ignored);
	uint base = GroupBase[group] + first;
	for (uint i = 0; i < chunks; ++i)
		Chunks[base + i] = uint2(slot, i * kChunkIndices);
}
