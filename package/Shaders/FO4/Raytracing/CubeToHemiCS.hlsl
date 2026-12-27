// SPDX-License-Identifier: GPL-3.0-only
// Projects the upper hemisphere of the sky reflection cube into the disc CERT samples on ray misses.
TextureCube<float4> CubeMap : register(t0);
SamplerState Sampler : register(s0);
RWTexture2D<float4> HemisphereOut : register(u0);

#ifndef RESOLUTION
#	define RESOLUTION 512
#endif

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) {
	if (id.x >= RESOLUTION || id.y >= RESOLUTION)
		return;

	const float2 uv = (float2(id.xy) + 0.5) / float(RESOLUTION);
	const float2 xy = uv * 2.0 - 1.0;
	const float r = length(xy);
	const float phi = atan2(xy.y, xy.x);
	const float z = 1.0 - r * r;
	const float k = sqrt(saturate(1.0 - z * z));
	const float3 dir = float3(k * cos(phi), k * sin(phi), z);

	HemisphereOut[id.xy] = float4(CubeMap.SampleLevel(Sampler, dir, 0.0).rgb, 1.0);
}
