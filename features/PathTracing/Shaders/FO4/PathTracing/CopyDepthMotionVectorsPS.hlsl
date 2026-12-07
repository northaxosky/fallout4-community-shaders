// SPDX-License-Identifier: GPL-3.0-only
// Copies path traced depth and motion vectors over the game's main depth and motion vectors.
// Culled raster geometry leaves the game targets holding only what is still rasterized.
Texture2D<float> TracedDepth : register(t0);
Texture2D<float4> TracedMotionVectors : register(t1);
Texture2D<float4> Traced : register(t2);

// Leading fields of the composite's PassCB; the rest is fog.
cbuffer CopyCB : register(b0)
{
	uint2 TraceExtent;
	float2 Pad;
};

struct PSOut
{
	float4 motionVectors : SV_Target0;  // rg: motion, a: blend against the game's
	float depth : SV_Depth;
};

PSOut main(float4 position : SV_Position)
{
	const uint2 pixel = min(uint2(position.xy), TraceExtent - 1);

	PSOut o;
	o.depth = TracedDepth.Load(int3(pixel, 0));
	// Misses keep the game's motion vectors; the sky is still rasterized.
	o.motionVectors = float4(TracedMotionVectors.Load(int3(pixel, 0)).xy, 0.0, Traced.Load(int3(pixel, 0)).a);
	return o;
}
