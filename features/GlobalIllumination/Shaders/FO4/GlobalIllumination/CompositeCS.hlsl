// SPDX-License-Identifier: GPL-3.0-only
#include "FO4/Depth.hlsli"
#include "FO4/Raytracing/SceneComposite.hlsli"

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) {
	uint width, height;
	Output.GetDimensions(width, height);
	if (id.x >= width || id.y >= height)
		return;

	float4 color = Scene.Load(int3(id, 0));
	const float depth = SceneDepth.Load(int3(id, 0));
	// FO4: keep filtered world light off hands and weapons.
	if (all(id < TraceExtent) && depth < 1.0 && !FO4Depth::IsFirstPerson(depth)) {
		float3 indirect = Traced.Load(int3(id, 0)).rgb;
		// FO4: the deferred composite already fogged the scene.
		if (FogEnabled) {
			float3 toPoint;
			float surfaceHeight;
			GetFogPoint(id, FO4Depth::ProjectionDepth(depth, false), toPoint, surfaceHeight);
			indirect *= 1.0 - saturate(FO4Fog::Evaluate(Fog, toPoint, surfaceHeight).amount);
		}
		color.rgb += indirect;
	}
	Output[id] = color;
}
