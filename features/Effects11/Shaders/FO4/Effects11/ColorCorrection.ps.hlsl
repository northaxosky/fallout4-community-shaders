// Same PCG dither and 16-bit scene input as Effects11/ColorCorrectionCS.hlsl.
// Use separate SRV and RTV bindings on hardware without typed FP16 UAV loads.
Texture2D<float4> SourceTexture : register(t0);

cbuffer ColorCorrectionParams : register(b1)
{
	float Brightness;
	float GammaCurve;
	uint FrameCount;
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

float4 main(float4 position : SV_POSITION) : SV_TARGET
{
	uint2 pixel = uint2(position.xy);
	float4 color = SourceTexture.Load(int3(pixel, 0));
	color.rgb = pow(abs(color.rgb), GammaCurve) * Brightness;
	float3 a = float3(pcg3d(uint3(pixel, FrameCount)));
	float3 b = float3(pcg3d(uint3(pixel, FrameCount + 4729u)));
	color.rgb += ((a - b) / float(0xFFFFFFFFu)) / 1023.0;
	return color;
}
