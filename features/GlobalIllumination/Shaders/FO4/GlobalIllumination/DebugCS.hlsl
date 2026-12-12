// SPDX-License-Identifier: GPL-3.0-only
// Tonemaps a raytracing target for the debug views.

Texture2D<float4> Source : register(t0);
RWTexture2D<unorm float4> Output : register(u0);

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) {
	const float3 radiance = max(Source.Load(int3(id, 0)).rgb, 0.0);
	Output[id] = float4(pow(radiance / (1.0 + radiance), 1.0 / 2.2), 1.0);
}
