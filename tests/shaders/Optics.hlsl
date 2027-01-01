#ifdef VIGNETTE_PROBE
#	include "FO4/FO4SharedData.hlsli"
#	include "FO4/PostProcessing/Vignette.hlsli"

cbuffer Probe : register(b0)
{
	float2 ProbeUV;
};

float4 PSVignette() : SV_Target
{
	return VignetteFactor(ProbeUV, FO4SharedData::PostVignette.xyz).xxxx;
}
#else
#	include "FO4/PostProcessing/Tonemap.ps.hlsl"

// The game cinematic shader routes the scene through the wave or camera map
// before combining flare and glare. Stop before the host's display transform.
float4 PSOptics(FullscreenTriangleVSOutput input) : SV_Target
{
	uint width, height, bands;
	PostLens.GetDimensions(width, height, bands);
	float2 uv = input.TexCoord;
	float3 scene;
	[branch] if (DiffractionEnabled > 0)
		scene = SamplePhysicalLensWave(Image, PostLens, PostLensSampler, input.TexCoord, uv);
	else if (bands == 3)
		scene = SamplePhysicalLensImage(Image, PostLens, PostLensSampler, input.TexCoord, uv);
	else scene = Image.Load(int3(input.Position.xy, 0)).rgb;
	return float4(PostComposite(scene, 0, input.Position.xy, input.TexCoord, uv, 1, 0, PostLensSampler), 1);
}
#endif
