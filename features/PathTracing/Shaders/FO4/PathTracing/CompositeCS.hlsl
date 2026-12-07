// SPDX-License-Identifier: GPL-3.0-only
// Replaces the raster scene with the path traced result wherever a primary ray hit.
// The raster scene was fogged by the deferred composite, so the traced color gets the same fog.
#include "FO4/Fog.hlsli"

Texture2D<float4> PathTraced : register(t0);  // a: 1 primary ray hit, 0 miss (sky stays rasterized)
Texture2D<float4> Scene : register(t1);
Texture2D<float> TracedDepth : register(t2);  // Unjittered world projection clip depth
SamplerState Sampler : register(s0);
RWTexture2D<float4> Output : register(u0);

// Shared with CopyDepthMotionVectorsPS, which reads only TraceExtent.
cbuffer PassCB : register(b0)
{
	uint2 TraceExtent;
	uint FogEnabled;
	uint Pad;
	row_major float4x4 ClipToCameraRelative;  // Inverse unjittered view-projection, row vectors
	float4 CameraRelative;                    // xyz: camera origin minus PosAdjust; w: PosAdjust.z
	FO4Fog::Params Fog;
};

float3 ApplyFog(float3 a_color, uint2 a_pixel)
{
	const float depth = TracedDepth.Load(int3(a_pixel, 0));
	if (depth >= 1.0)
		return a_color;

	const float2 uv = (float2(a_pixel) + 0.5) / float2(TraceExtent);
	const float4 relative = mul(float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0), ClipToCameraRelative);
	const float3 position = relative.xyz / relative.w;
	return FO4Fog::Apply(Fog, a_color, position - CameraRelative.xyz, position.z + CameraRelative.w);
}

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID)
{
	uint width, height;
	Output.GetDimensions(width, height);
	if (id.x >= width || id.y >= height)
		return;

	const float4 scene = Scene.Load(int3(id, 0));
	if (id.x >= TraceExtent.x || id.y >= TraceExtent.y)
	{
		Output[id.xy] = scene;
		return;
	}

	const float4 traced = PathTraced.Load(int3(id, 0));
	float3 color = traced.rgb;
	if (FogEnabled && traced.a > 0.0)
		color = ApplyFog(color, id);
	Output[id.xy] = float4(lerp(scene.rgb, color, saturate(traced.a)), scene.a);
}
