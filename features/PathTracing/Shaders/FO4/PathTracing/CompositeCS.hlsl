// SPDX-License-Identifier: GPL-3.0-only
// Replaces the raster scene with the path traced result wherever a primary ray hit.
Texture2D<float4> PathTraced : register(t0);  // a: 1 primary ray hit, 0 miss (sky stays rasterized)
Texture2D<float4> Scene : register(t1);
SamplerState Sampler : register(s0);
RWTexture2D<float4> Output : register(u0);

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID)
{
	uint width, height;
	Output.GetDimensions(width, height);
	if (id.x >= width || id.y >= height)
		return;

	// The trace can run at a different resolution than the scene target.
	const float2 uv = (float2(id.xy) + 0.5) / float2(width, height);
	const float4 traced = PathTraced.SampleLevel(Sampler, uv, 0);
	const float4 scene = Scene[id.xy];
	Output[id.xy] = float4(lerp(scene.rgb, traced.rgb, saturate(traced.a)), scene.a);
}
