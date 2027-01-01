#include "FO4/PostProcessing/Tonemap.ps.hlsl"

// Compare the linear composite before the game applies its cinematic curve.
// FO4 always supplies b5 at unit pre-exposure for the cinematic pass.
float4 PSExposure(FullscreenTriangleVSOutput input) : SV_Target
{
	float3 scene = Image.Load(int3(input.Position.xy, 0)).rgb;
	float target;
	float exposure = PostExposure(1.0, 0.0, target);
	return float4(PostComposite(scene, 0, input.Position.xy, input.TexCoord, input.TexCoord, exposure, target, ImageSampler), 1);
}

// The row holds the game gain and the upper bound, lower bound and target
// normally supplied by the engine's image-space constants.
float4 PSMeter(FullscreenTriangleVSOutput input) : SV_Target
{
	float4 sampleData = Image.Load(int3(input.Position.xy, 0));
	float target;
	float gain = PostExposure(sampleData.x, sampleData.yzw, target);
	return float4(gain, target, 0, 1);
}

// Hold the game adaptation at its real one-texel size. Exercise the
// linear cinematic draw before grading and tonemapping.
float4 PSLensMeter(FullscreenTriangleVSOutput input) : SV_Target
{
	float3 scene = Image.Load(int3(input.Position.xy, 0)).rgb;
	float exposure = CinematicExposure(Avg.Load(int3(0, 0, 0)).x, Param.xyz);
	float target;
	exposure = PostExposure(exposure, Param.xyz, target);
	return float4(PostComposite(scene, 0, input.Position.xy, input.TexCoord, input.TexCoord, exposure, target, ImageSampler), 1);
}
