#define PSHADER
#ifndef FO4CS_SUBSTRATE
#	define FO4CS_SUBSTRATE
#endif
#define BLEND 4
#define HDR_OUTPUT
#define FO4_POST_PROCESSING
#include "FO4/FO4SharedData.hlsli"
#include "FO4/PostProcessing/Border.hlsli"
#include "FO4/PostProcessing/Diffraction.hlsli"
#include "FO4/PostProcessing/GradeCurve.hlsli"
#include "FO4/PostProcessing/Grading.hlsli"
#include "FO4/PostProcessing/LocalExposure.hlsli"
#include "FO4/PostProcessing/Purkinje.hlsli"
#include "FO4/PostProcessing/Vignette.hlsli"
#include "PostProcessing/PhysicalLensImaging/mapping.hlsli"

Texture2D<float4> PostScene : register(t86);
Texture2D<float4> PostFlare : register(t87);
Texture2DArray<float4> PostLens : register(t88);
SamplerState PostLensSampler : register(s11);
Texture2D<float4> PostGlare : register(t89);

Texture3D<float4> GradingLUT : register(t62);
#include "FO4/PostProcessing/Bloom.hlsli"
StructuredBuffer<float> PostAdaptation : register(t64);

// AutoExposureCB occupies c0-c2. Its padding holds the final bloom upsample.
// The FO4 composite reads the additional exposure mix from c3.
cbuffer PostCompositeData : register(b3)
{
	float2 PostRange : packoffset(c0.z);
	float PostCompensation : packoffset(c1.y);
	float PurkinjeStartEV : packoffset(c1.z);
	float PurkinjeMaxEV : packoffset(c1.w);
	float PurkinjeStrength : packoffset(c2.x);
	float PostTarget : packoffset(c2.y);
	float PostRadius : packoffset(c2.z);
	float PostMix : packoffset(c2.w);
	float4 PostFlareTint : packoffset(c4);
	float PostStrength : packoffset(c3.x);
	float PostImageSpace : packoffset(c3.y);
	uint PostVignetteApplied : packoffset(c3.z);
};

// Skyrim CS Composite resolves the half-resolution flare in five taps.
float3 SampleBicubicCatmullRom(Texture2D<float4> tex, SamplerState samp, float2 uv, float2 texSize)
{
	float2 samplePos = uv * texSize;
	float2 tc = floor(samplePos - 0.5) + 0.5;
	float2 f = samplePos - tc;
	float2 f2 = f * f;
	float2 f3 = f2 * f;

	// Catmull-Rom weights
	float2 w0 = f2 - 0.5 * (f3 + f);
	float2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
	float2 w2 = -1.5 * f3 + 2.0 * f2 + 0.5 * f;
	float2 w3 = 0.5 * (f3 - f2);

	// Collapse the center weights; retain the existing five-tap approximation.
	float2 w12 = w1 + w2;
	float2 tc0 = (tc - 1.0) / texSize;
	float2 tc12 = (tc + w2 / w12) / texSize;
	float2 tc3 = (tc + 2.0) / texSize;

	float3 result =
		tex.SampleLevel(samp, float2(tc12.x, tc0.y), 0).rgb * (w12.x * w0.y) +
		tex.SampleLevel(samp, float2(tc0.x, tc12.y), 0).rgb * (w0.x * w12.y) +
		tex.SampleLevel(samp, float2(tc12.x, tc12.y), 0).rgb * (w12.x * w12.y) +
		tex.SampleLevel(samp, float2(tc3.x, tc12.y), 0).rgb * (w3.x * w12.y) +
		tex.SampleLevel(samp, float2(tc12.x, tc3.y), 0).rgb * (w12.x * w3.y);

	// The 4 corner taps have very small weights, skip for performance
	return max(result, 0.0);
}

float PostExposure(float exposure, float3 params, out float meterTarget)
{
	meterTarget = PostTarget;
	if (PostTarget > 0.0) {
		// Fallout 4 has already blended the current weather and image-space modifiers.
		// FXC can optimise away isfinite under the game's shader flags.
		bool valid = all((asuint(params.xyz) & 0x7F800000u) != 0x7F800000u) && params.x > 0.0 && params.y >= 0.0 && params.x >= params.y && params.z > 0.0;
		float luminance = clamp(PostAdaptation[0], PostRange.x, PostRange.y);
		if (PostStrength >= 1.0 && (PostImageSpace <= 0.0 || !valid))
			return PostTarget * PostCompensation / luminance;

		float metered = PostTarget / luminance;
		if (PostImageSpace > 0.0 && valid) {
			meterTarget = params.z;
			metered = clamp(meterTarget / (PostAdaptation[0] + 0.001), params.y, params.x);
		}
		// Mix in stops. Invalid game exposure must not leak into the fallback.
		if (PostStrength < 1.0 && (PostImageSpace <= 0.0 || valid) && (asuint(exposure) & 0x7F800000u) != 0x7F800000u)
			metered = exp2(lerp(log2(max(exposure, 1e-6)), log2(metered), PostStrength));
		exposure = PostCompensation * metered;
	}
	return exposure;
}

float3 PostComposite(float3 scene, float3 bloom, float2 position, float2 texCoord, float2 sceneUV, float exposure, float meterTarget, SamplerState linearClamp)
{
	// FO4 mixes the game and histogram exposures before resolving the local base.
	float localExposure = 1.0;
	[branch] if (InputWidth > 0)
	{
		if (PostTarget <= 0.0)
			exposure = ManualExposure;
		[branch] if (Strength > 0.0)
		{
			float baseLogLuminance = ResolveBaseLuminance(min(uint2(saturate(sceneUV) * uint2(InputWidth, InputHeight)), uint2(InputWidth, InputHeight) - 1), linearClamp);
			float exposedMiddleGrey = meterTarget > 0.0 ? meterTarget * PostCompensation : 0.18;
			localExposure = ComputeLocalExposure(scene, baseLogLuminance, exposure, exposedMiddleGrey);
		}
	}
	float4 lens = FO4SharedData::PostVignette;
	// With no intermediate consumers the same operation can stay fused into this draw.
	if (lens.z > 0.0 && !PostVignetteApplied)
		scene *= VignetteFactor(position * SharedData::BufferDim.zw, lens.xyz);
	float4 grade = FO4SharedData::PostGrade;
	float3 highlights = bloom * grade.y;
	[branch] if (PostFlareTint.w > 0)
	{
		uint width, height;
		PostFlare.GetDimensions(width, height);
		if (width && height) {
			float2 uv = position * SharedData::BufferDim.zw;
			float3 flare = SampleBicubicCatmullRom(PostFlare, linearClamp, uv, float2(width, height));
			float3 tint = lerp(1.0, PostFlareTint.rgb, saturate(distance(uv, 0.5) * 2.0));
			highlights += f16tof32(f32tof16(flare * tint * PostFlareTint.w));
		}
	}
	uint glareWidth, glareHeight;
	PostGlare.GetDimensions(glareWidth, glareHeight);
	if (glareWidth && glareHeight) {
		// Follow the scene's per-band coordinates and transmission. The wave
		// tail has already been added to the scene and must not be added twice.
		uint mapWidth, mapHeight, mapBands;
		PostLens.GetDimensions(mapWidth, mapHeight, mapBands);
		float3 correction;
		[branch] if (mapBands == 3 && DiffractionEnabled != 1) {
			float2 unused;
			correction = SamplePhysicalLensImage(PostGlare, PostLens, linearClamp, texCoord, unused);
		} else
			correction = PostGlare.Load(int3(position, 0)).rgb;
		// Only the available scene light can be removed, never bloom or flare.
		highlights += max(correction, -max(0, scene * localExposure));
	}
	uint ghostWidth, ghostHeight, bands;
	TexPhysicalFlare.GetDimensions(ghostWidth, ghostHeight, bands);
	[branch] if (bands == 3)
		highlights += SamplePhysicalFlare(linearClamp, texCoord, float2(ghostWidth, ghostHeight));

	// Match PSComposite's resolve order. Only the scene gets local exposure.
	float3 color = PostTarget > 0.0 ?
	                   scene * exposure * localExposure + highlights * exposure :
	                   (scene * localExposure + highlights) * exposure;
	color *= grade.x;
	[branch] if (PostTarget > 0.0 && PurkinjeStrength > 1e-3)
	{
		float ev = log2(max(PostAdaptation[0], 1e-6)) + 3.0;
		float width = max(PurkinjeStartEV - PurkinjeMaxEV, 1e-5);
		float shift = lerp(PurkinjeStrength, 0.0, saturate((ev - PurkinjeMaxEV) / width));
		if (shift > 1e-3)
			color = Scotopic::PurkinjeShift(max(color, 0.0), shift);
	}
	if (grade.z != 1.0)
		color = LinearContrast(color, grade.z, grade.w);
	return color;
}

#include "ISHDR.hlsl"
