#ifndef FO4_POST_GRADING
#define FO4_POST_GRADING
#ifndef POST_PROCESSING_COLOR_GRADING_APPLY_HLSLI
#	include "PostProcessing/common.hlsli"
#else
// Match ApplyLUT's order of operations. Dividing by grey before log2
// changes the interpolation weights even when the two volumes are identical.
float3 EncodeGrade(float3 color)
{
	float3 code = LinearToLog(max(color, 0.0) + LogToLinear(0));
	// FXC can drop the lower saturation bound after max, leaving black just
	// below the first texel centre. Preserve it explicitly at the boundary.
	code = color <= 0.0 ? 0.0 : code;
	return code * ((LUT_SIZE - 1.0) / LUT_SIZE) + (0.5 / LUT_SIZE);
}
#endif

Texture2D<float4> PostLut2D : register(t78);
Texture3D<float4> PostLut3D : register(t79);

cbuffer PostGradeData : register(b11)
{
	float3 PostInputMin;
	float PostInputGamma;
	float3 PostInputMax;
	int PostLutType;
	float3 PostGameBlend;
	float PostGameFade;
	uint PostBypass;
	uint PostAutoHDR;
	float PostLutStrength;
};

// The FO4 draw already has a linear clamp sampler. Use texel centres for each blue slice.
float3 SampleExternalLut(float3 color, SamplerState samp)
{
	float3 uv = saturate((color - PostInputMin) / (PostInputMax - PostInputMin));
	uint3 size;
	[branch] if (PostLutType == 3)
	{
		PostLut3D.GetDimensions(size.x, size.y, size.z);
		return PostLut3D.SampleLevel(samp, (uv * (size - 1) + 0.5) / size, 0).rgb;
	}
	PostLut2D.GetDimensions(size.x, size.y);
	if (PostLutType == 0) {
		float y = Color::RGBToLuminance(color);
		float x = saturate((y - PostInputMin.x) / (PostInputMax.x - PostInputMin.x));
		float target = PostLut2D.SampleLevel(samp, float2((x * (size.x - 1) + 0.5) / size.x, 0.5), 0).r;
		return color * (target / (y + 1e-8));
	}
	if (PostLutType == 1) {
		uv = (uv * (size.x - 1) + 0.5) / size.x;
		return float3(PostLut2D.SampleLevel(samp, float2(uv.r, 0.5), 0).r,
			PostLut2D.SampleLevel(samp, float2(uv.g, 0.5), 0).g,
			PostLut2D.SampleLevel(samp, float2(uv.b, 0.5), 0).b);
	}
	uint slices = size.x / size.y;
	float z = uv.z * (slices - 1);
	float2 loc = uv.xy * (size.y - 1) + 0.5;
	loc.x += floor(z) * size.y;
	float2 next = loc;
	next.x += size.y;
	return lerp(PostLut2D.SampleLevel(samp, loc / size.xy, 0).rgb, PostLut2D.SampleLevel(samp, next / size.xy, 0).rgb, frac(z));
}

float3 ExternalGrade(float3 color, SamplerState samp)
{
	[branch] if (PostLutStrength <= 0.0) return color;
	return lerp(color, SampleExternalLut(color, samp), saturate(PostLutStrength));
}
#endif
