// SPDX-License-Identifier: GPL-3.0-only
// Adds the traced indirect light to the raster scene, which keeps its direct light.
#include "FO4/Raytracing/SceneComposite.hlsli"

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) {
	uint width, height;
	Output.GetDimensions(width, height);
	if (id.x >= width || id.y >= height)
		return;

	float4 color = Scene.Load(int3(id, 0));
	const float depth = WorldDepth.Load(int3(id, 0));
	if (all(id < TraceExtent) && depth < 1.0) {
		float3 indirect = Traced.Load(int3(id, 0)).rgb;
		// FO4: the deferred composite already fogged the scene, so fog attenuates the added light.
		if (FogEnabled) {
			float3 toPoint;
			float surfaceHeight;
			GetFogPoint(id, depth, toPoint, surfaceHeight);
			indirect *= 1.0 - saturate(FO4Fog::Evaluate(Fog, toPoint, surfaceHeight).amount);
		}
		color.rgb += indirect;
	}
	Output[id] = color;
}
