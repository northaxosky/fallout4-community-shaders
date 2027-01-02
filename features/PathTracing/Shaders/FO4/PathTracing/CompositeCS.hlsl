// SPDX-License-Identifier: GPL-3.0-only
// Replaces the raster scene with the path traced result wherever a primary ray hit (Traced.a is 1).
// The raster scene was fogged by the deferred composite, so the traced color gets the same fog.
#include "FO4/Raytracing/SceneComposite.hlsli"

float3 ApplyFog(float3 a_color, uint2 a_pixel)
{
	const float depth = SceneDepth.Load(int3(a_pixel, 0));
	if (depth >= 1.0)
		return a_color;

	float3 toPoint;
	float height;
	GetFogPoint(a_pixel, depth, toPoint, height);
	return FO4Fog::Apply(Fog, a_color, toPoint, height, false);
}

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) {
	uint width, height;
	Output.GetDimensions(width, height);
	if (id.x >= width || id.y >= height)
		return;

	const float4 scene = Scene.Load(int3(id, 0));
	if (id.x >= TraceExtent.x || id.y >= TraceExtent.y) {
		Output[id.xy] = scene;
		return;
	}

	const float4 traced = Traced.Load(int3(id, 0));
	float3 color = traced.rgb;
	if (FogEnabled && traced.a > 0.0)
		color = ApplyFog(color, id);
	Output[id.xy] = float4(lerp(scene.rgb, color, saturate(traced.a)), scene.a);
}
