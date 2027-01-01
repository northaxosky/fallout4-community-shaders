#ifndef FO4_POST_PROCESSING_BLOOM
#define FO4_POST_PROCESSING_BLOOM

Texture2D<float4> PostBloom : register(t63);
SamplerState PostBloomSampler : register(s12);

float3 SamplePostBloom(float2 uv, float2 pixelSize, float radius, float intensity)
{
	float3 result = 0;
	[unroll] for (int x = -1; x <= 1; ++x)
		[unroll] for (int y = -1; y <= 1; ++y)
			result += (1 << (!x + !y)) * 0.0625 * PostBloom.SampleLevel(PostBloomSampler, uv + float2(x, y) * pixelSize * radius, 0).rgb;
	return f16tof32(f32tof16(result * intensity));
}
#endif
