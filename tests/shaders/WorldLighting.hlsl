// Constant fields on a full-screen triangle give each world shader one known ray.
cbuffer WorldInputs : register(b0)
{
	float4 ProbeColor;
	float4 ProbePosition;
	float2 ProbeUV;
	float ProbeFade;
	uint ProbeMode;
};

#if defined(VSHADER) && defined(BSEFFECT_PS_SOURCE)
struct VS_OUTPUT
{
	float4 position: SV_POSITION;
	float4 texCoord: TEXCOORD0;
	float4 color: COLOR0;
	float4 fog: COLOR1;
	float3 particle: TEXCOORD5;
};

VS_OUTPUT main(uint id : SV_VertexID)
{
	VS_OUTPUT output;
	float2 uv = float2((id << 1) & 2, id & 2);
	output.position = float4(uv * float2(2, -2) + float2(-1, 1), ProbePosition.z, 1);
	output.texCoord = float4(ProbeUV, ProbeFade, 1);
	output.color = ProbeColor;
	output.fog = 0;
	output.particle = float3(0, 0, 7);
	return output;
}
#elif defined(VSHADER)
struct VS_OUTPUT
{
	float4 position: SV_POSITION;
#	if defined(TEX) || defined(HORIZFADE)
	float2 uv: TEXCOORD0;
#	endif
#	ifdef TEXLERP
	float2 uv1: TEXCOORD1;
#	endif
#	ifdef HORIZFADE
	float fade: TEXCOORD2;
#	endif
	float4 color: COLOR0;
	float4 current: POSITION0;
	float4 previous: POSITION1;
#	if defined(DITHER) && !defined(TEX)
	nointerpolation float3 horizon: TEXCOORD3;
	nointerpolation float3 zenith: TEXCOORD4;
#	endif
};

VS_OUTPUT main(uint id : SV_VertexID)
{
	VS_OUTPUT output;
	float2 uv = float2((id << 1) & 2, id & 2);
	output.position = float4(uv * float2(2, -2) + float2(-1, 1), 1, 1);
#	if defined(TEX) || defined(HORIZFADE)
	output.uv = ProbeUV;
#	endif
#	ifdef TEXLERP
	output.uv1 = ProbeUV;
#	endif
#	ifdef HORIZFADE
	output.fade = ProbeFade;
#	endif
	output.color = ProbeColor;
	output.current = float4(ProbePosition.xyz, 1);
	output.previous = output.current;
#	if defined(DITHER) && !defined(TEX)
	output.horizon = float3(1, 0, 0);
	output.zenith = float3(0, 0, 1);
#	endif
	return output;
}
#elif defined(PROBE_EFFECT_CLOUDS)
#	include "FO4/EffectLightingConsumer.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
#	ifdef FO4_PRESET_CLOUD_MATERIAL
	bool preset = FO4EffectLighting::PresetCloudOnly();
#	else
	bool preset = false;
#	endif
	if (ProbeMode == 1)
		return float4(preset, 0, 0, 1);
	float3 light = FO4EffectLighting::GetLightingColor(ProbeColor.rgb, position.xyz);
	float3 unlit = FO4_EFFECT_UNLIT(float3(1, 1, 1), light);
	return float4(light.r, lerp(unlit.g, light.g, ProbeFade), unlit.b, preset);
}
#else
#	include "FO4/AmbientConsumer.hlsli"
#	include "FO4/Fog.hlsli"
#	include "FO4/PostProcessing/Vignette.hlsli"

float4 main() : SV_Target0
{
	if (ProbeMode == 0)
		return float4(FO4Preset::LocalLight(ProbeColor.rgb), 1);
	if (ProbeMode == 1)
		return float4(FO4Ambient::Diffuse(ProbeColor.rgb, ProbePosition.xyz, float3(0, 0, 1)), 1);
	if (ProbeMode == 2)
		return float4(FO4Ambient::DiffuseAlbedo(float3(0, 0, 1), ProbePosition.xyz, ProbeColor.rgb, 1), 1);
	if (ProbeMode == 3)
		return float4(FO4Ambient::Specular(ProbeColor.rgb), 1);
	if (ProbeMode == 5)
		return float4(FO4Ambient::ScaleSpecular(ProbeColor.rgb), FO4Ambient::SpecularRoughness(ProbeColor.r));
	if (ProbeMode == 4) {
		// Red tracks the distance ramp, green tracks height, alpha measures blend weight.
		FO4Fog::Params fog = FO4Fog::MakeParams(float4(1, 0, .25, 0),
			float4(0, 0, .25, 1), float4(0, 1, .25, 1),
			float4(1, 0, .25, .5), float4(1, 1, .25, 1), float4(1, 1, 0, 0),
			float4(1, 0, 0, ProbeColor.w), float4(ProbeColor.rgb, ProbeFade));
		FO4Fog::Result result = FO4Fog::Evaluate(fog, ProbePosition.xyz, ProbePosition.w);
		return float4(result.color, result.amount);
	}
	return VignetteFactor(ProbeUV, FO4SharedData::PostVignette.xyz).xxxx;
}
#endif
