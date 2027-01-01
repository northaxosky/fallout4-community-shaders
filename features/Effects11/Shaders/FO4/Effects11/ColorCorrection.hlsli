// FO4 expands the unsigned scene to FP16 before the compute fallback.
// Both passes need the original format to decide whether to add noise.
cbuffer ColorCorrectionParams : register(b0)
{
	float Brightness;
	float GammaCurve;
	uint FrameCount;
	uint SkipDither;
};

uint3 pcg3d(uint3 v)
{
	v = v * 1664525u + 1013904223u;
	v.x += v.y * v.z;
	v.y += v.z * v.x;
	v.z += v.x * v.y;
	v ^= v >> 16u;
	v.x += v.y * v.z;
	v.y += v.z * v.x;
	v.z += v.x * v.y;
	return v;
}

float4 CorrectColor(float4 color, uint2 pixel)
{
	color.rgb = pow(abs(color.rgb), GammaCurve) * Brightness;
	if (SkipDither == 0u) {
		float3 a = float3(pcg3d(uint3(pixel, FrameCount)));
		float3 b = float3(pcg3d(uint3(pixel, FrameCount + 4729u)));
		color.rgb += ((a - b) / float(0xFFFFFFFFu)) / 1023.0;
	}
	return color;
}
