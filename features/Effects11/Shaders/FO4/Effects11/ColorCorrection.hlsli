// Only the signed scene needs dither. The pixel pass can read either format.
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
