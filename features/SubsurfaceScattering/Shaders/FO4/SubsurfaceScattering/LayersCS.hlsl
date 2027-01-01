#include "Common/Color.hlsli"
#include "Common/ColorManagement.hlsli"
#include "Common/GBuffer.hlsli"
#include "Common/Game.hlsli"
#include "Common/Random.hlsli"
#include "Common/SharedData.hlsli"
#include "SubsurfaceScattering/SSSCommon.hlsli"

Texture2D<float4> Irradiance : register(t0);
Texture2D<float> Depth : register(t1);
Texture2D<float2> Mask : register(t2);
Texture2D<float4> Albedo : register(t3);
Texture2D<float2> Normals : register(t4);
RWTexture2D<float4> Scene : register(u0);

cbuffer SkinLayers : register(b0)
{
	float Radius;
	float Amount;
	float Translucency;
	float Phase;
	float2 Strength;
	float2 Saturation;
	float2 Mixture;
	float2 Projection;
};

float3 PigmentScale(float3 colour, float saturation)
{
	// Remove the chromatic part of the pigment without brightening a
	// weak channel. A neutral pigment reflects equally in all channels.
	float neutral = min(colour.r, min(colour.g, colour.b));
	float y = dot(colour, float3(0.2126, 0.7152, 0.0722));
	float3 tint = saturation < 0.0 ? lerp(colour, neutral.xxx, -saturation) :
	                                 max(0.0, lerp(y.xxx, colour, 1.0 + saturation));
	return tint / max(colour, EPSILON_DIVISION);
}

// Henyey-Greenstein phase relative to isotropic scattering.
float DirectionWeight(float cosine)
{
	float g2 = Phase * Phase;
	float inv = rsqrt(max(1.0 + g2 - 2.0 * Phase * cosine, EPSILON_DIVISION));
	return (1.0 - g2) * inv * inv * inv;
}

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	pixel += DispatchOrigin;
	if (any(pixel >= uint2(SharedData::BufferDim.xy)) || !Mask[pixel].x || Amount <= 0)
		return;

	float z = SharedData::GetScreenDepth(Depth[pixel]);
	if (z <= 0)
		return;
	float4 original = Scene[pixel];
	float3 inputLight = Irradiance[pixel].rgb;
	float3 normal = GBuffer::DecodeNormal(Normals[pixel]);
	float3 albedo = SSSDecodeAlbedo(Albedo[pixel].rgb);
	float4 profile = Mask[pixel].y > 0 ? MeanFreePathHuman : MeanFreePathBase;
	float3 path = max(EPSILON_DIVISION, profile.rgb * profile.w);
	float2 uv = (pixel + 0.5) * SharedData::BufferDim.zw;
	float2 resolution = FrameBuffer::DynamicResolutionParams1.xy;
	float2 uvPerMM = 0.5 * Projection * resolution / (z * GAME_UNIT_TO_CM * 10.0);
	float3 eye = normalize(float3((1.0 - 2.0 * uv / resolution) * float2(1, -1) / Projection, -1));
	float3 outer = 0, inner = 0, sumOuter = 0, sumInner = 0;
	uint seed = Random::pcg3d(uint3(pixel, SharedData::FrameCount)).x;
	float jitter = Random::f1(seed);
	float rotation = Random::f1(seed);
	// Uniform radial samples. The area factor cancels the 1/r in the
	// normalised diffusion profile. Its two exponential terms integrate
	// the short and long paths separately over the visible skin.
	[loop] for (uint i = 0; i < BurleySamples && Radius > 0; ++i)
	{
		float r = Radius * (i + jitter) / BurleySamples;
		float2 dir;
		sincos(2.0 * Math::PI * Random::R1Sequence(i, rotation), dir.y, dir.x);
		float2 sampleUV = uv + dir * r * uvPerMM;
		if (any(sampleUV < 0) || any(sampleUV >= resolution))
			continue;
		uint2 q = uint2(sampleUV * SharedData::BufferDim.xy);
		if (!Mask[q].x || Mask[q].y != Mask[pixel].y)
			continue;
		float dz = (SharedData::GetScreenDepth(Depth[q]) - z) * GAME_UNIT_TO_CM * 10.0;
		float distance = length(float2(r, dz));
		if (distance > Radius)
			continue;
		float3 ray = float3(-dir.x * r, dir.y * r, -dz) / max(distance, EPSILON_DIVISION);
		float alignment = dot(normal, GBuffer::DecodeNormal(Normals[q]));
		float3 attenuation = exp(-distance / (3.0 * path));
		float3 epidermal = attenuation * attenuation * attenuation * saturate(alignment);
		float3 subdermal = attenuation * lerp(saturate(alignment), DirectionWeight(dot(ray, eye)), Translucency);
		float3 light = Irradiance[q].rgb;
		outer += epidermal * light;
		inner += subdermal * light;
		sumOuter += epidermal;
		sumInner += subdermal;
	}
	outer = (sumOuter > EPSILON_DIVISION) ? outer / max(sumOuter, EPSILON_DIVISION) : inputLight;
	inner = (sumInner > EPSILON_DIVISION) ? inner / max(sumInner, EPSILON_DIVISION) : inputLight;
	// Strength attenuates the scattered path. Mix controls how much
	// of the direct path is replaced even when that layer absorbs all light.
	// Single-scattering albedo for a scattering to absorption ratio.
	float2 scatter = Strength / (1.0 + Strength);
	// Use the same albedo for low-reflectance protection during extraction and recombination.
	float3 scene = ColorManagement::SceneToLinear(original.rgb);
	float3 top = SSSApplyAlbedo(outer * PigmentScale(albedo, Saturation.x), scene, albedo, SSS_SCATTER_MODE_POST);
	float3 deep = SSSApplyAlbedo(inner * PigmentScale(albedo, Saturation.y), scene, albedo, SSS_SCATTER_MODE_POST);
	float3 blurred = lerp(scene, scatter.x * top, Mixture.x);
	blurred = lerp(blurred, scatter.y * deep, Mixture.y);
	Scene[pixel] = float4(ColorManagement::LinearToScene(lerp(scene, blurred, Amount)), original.a);
}
