// SPDX-License-Identifier: GPL-3.0-only
// Copies path traced depth and motion vectors over the game's main depth and motion vectors.
// Culled raster geometry leaves the game targets holding only what is still rasterized.
Texture2D<float> TracedDepth : register(t0);
Texture2D<float4> TracedMotionVectors : register(t1);
Texture2D<float4> Traced : register(t2);

cbuffer CopyCB : register(b0)
{
	float2 InvTargetSize;
	float2 Pad;
};

struct PSOut
{
	float4 motionVectors : SV_Target0;  // rg: motion, a: blend against the game's
	float depth : SV_Depth;
};

PSOut main(float4 position : SV_Position)
{
	uint width, height;
	TracedDepth.GetDimensions(width, height);
	const float2 uv = position.xy * InvTargetSize;
	const int3 pixel = int3(min(uint2(uv * float2(width, height)), uint2(width, height) - 1), 0);

	PSOut o;
	o.depth = TracedDepth.Load(pixel);
	// Misses keep the game's motion vectors; the sky is still rasterized.
	o.motionVectors = float4(TracedMotionVectors.Load(pixel).xy, 0.0, Traced.Load(pixel).a);
	return o;
}
