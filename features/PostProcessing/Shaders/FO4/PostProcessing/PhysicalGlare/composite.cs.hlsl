#include "Common/PreExposure.hlsli"
#include "FO4/PostProcessing/Radiance.hlsli"
// Physical Glare — Scene composite with energy conservation
// Community Shaders / Post Processing — Author: Jiaye, 2026
//
// Reconstructs the signed change in scene light from the cropped IFFT.
// Light spread into the padding lies outside the frame.
//
// Energy conservation: the bright threshold contribution is subtracted from
// the scene and replaced by the convolved (spread) version.  At Intensity=1.0
// total luminous energy is redistributed, not added.
//
// Only the center region [P, 1−P) of the IFFT output is read, corresponding
// to the non-padded scene area (P = PaddingRatio) [1, section 2.5].
//
// References:
//   [1] Delavennat (2021), Physically-based Real-time Glare, LiU.

Texture2D<float4> TexScene : register(t0);     // Original scene (full resolution)
Texture2D<float4> TexIFFT_RGB : register(t1);  // Packed RGB real components (FFT resolution)

RWTexture2D<float4> RWTexOutput : register(u0);  // Final composited output (full resolution)

cbuffer GlareCB : register(b1)
{
	float Threshold;
	float Intensity;
	float ScatterStrength;
	uint ApertureMode;

	int ApertureBlades;
	float ApertureRotation;
	float AdaptSpeed;
	float DeltaTime;

	uint FFTResolution;
	float PaddingRatio;
	float ScreenWidth;
	float ScreenHeight;

	uint ChannelIndex;
	float FresnelExponent;
	float ChromaticSpread;
	float ApertureSize;

	float PSFSharpness;
	float PSFNoiseFloor;
	uint EnableEyelashes;
	float EyelashCurvature;

	// (remaining fields omitted — only needed by aperture/PSF shaders)
	// Row 5-10: eye/lens mode params (not needed here)
	uint EyelashCount;
	float EyelashLength;
	uint ParticleCount;
	float ParticleSize;
	uint GratingCount;
	float GratingStrength;
	float TearFilmStrength;
	float TearFilmSpeed;
	uint TearFilmComplexity;
	float TearFilmTime;
	uint SutureBranches;
	float SutureStrength;
	float SutureWidth;
	uint StarburstCount;
	float StarburstStrength;
	float StarburstIrregularity;
	uint DustCount;
	float DustSize;
	uint BladeRoughnessFreq;
	float BladeRoughnessAmp;
	uint ScratchCount;
	float ScratchOpacity;
	float ScratchLength;
	float ScratchWidth;
	float SphericalAberration;
	uint UseAP1;
	float KernelScale;
	float _pad11;
};

// Integrate a softened grid cell over a screen pixel. In grid units the
// two box widths are d and 1-d. Their sum is one, so each axis needs just
// the two adjacent texels. This keeps unit area without negative lobes.
float2 GlareWeights(float2 fraction, float2 d)
{
	float2 a = min(d, 1 - d);
	float2 b = 1 - a;
	float2 g = min(fraction, 1 - fraction);
	float2 ramp = 0.5 * g * g / max(a, 1e-7);
	float2 weight = (g < a ? ramp : g - 0.5 * a) / b;
	return fraction < 0.5 ? weight : 1 - weight;
}

float3 ReconstructGlare(uint2 tid, uint2 extent, uint sceneSize, uint padding)
{
	[branch] if (all(extent >= sceneSize))
	{
		float2 d = float(sceneSize) / float2(extent);
		float2 position = (float2(tid) + 0.5) * d - 0.5;
		int2 base = int2(floor(position));
		float2 weight = GlareWeights(position - base, d);
		uint2 lo = uint2(max(base, 0)) + padding;
		uint2 hi = uint2(min(base + 1, int(sceneSize) - 1)) + padding;
		float3 top = lerp(TexIFFT_RGB[lo].rgb, TexIFFT_RGB[uint2(hi.x, lo.y)].rgb, weight.x);
		float3 bottom = lerp(TexIFFT_RGB[uint2(lo.x, hi.y)].rgb, TexIFFT_RGB[hi].rgb, weight.x);
		return lerp(top, bottom, weight.y);
	}

	// A small render target can cover more than two cells per pixel.
	// Average only the part of each grid cell inside this pixel.
	uint2 start = tid * sceneSize;
	uint2 end = start + sceneSize;
	uint2 first = start / extent;
	uint2 limit = (end + extent - 1) / extent;
	float3 sum = 0;
	[loop] for (uint y = first.y; y < limit.y; ++y)
	{
		[loop] for (uint x = first.x; x < limit.x; ++x)
		{
			uint2 p = uint2(x, y);
			uint2 overlap = min(end, (p + 1) * extent) - max(start, p * extent);
			sum += TexIFFT_RGB[p + padding].rgb * float(overlap.x * overlap.y);
		}
	}
	return sum / float(sceneSize * sceneSize);
}

[numthreads(8, 8, 1)] void CS_Composite(uint2 tid : SV_DispatchThreadID) {
	uint2 extent = uint2(ScreenWidth, ScreenHeight);
	if (any(tid >= extent))
		return;

	uint padding = uint(float(FFTResolution) * PaddingRatio);
	uint sceneSize = FFTResolution - 2 * padding;
	float3 scene = FiniteRadiance(TexScene[tid].rgb);
	float3 glare = max(0, ReconstructGlare(tid, extent, sceneSize, padding));

	// Sanitize extreme values
#if !defined(ENABLE_LL)
	glare = min(glare, 65000.0);
#endif

	// Subtract the same bright component that was integrated in CS_Threshold.
	float3 bright = max(0, scene - PreExposure::Encode(Threshold));
	float3 output = (glare - bright) * Intensity;

	// FO4 adds this signed FP16 correction to the original scene. At high
	// intensity, at most the extracted bright component can be removed.
	output = clamp(output, -min(bright, 65504.0), 65504.0);

	RWTexOutput[tid] = float4(output, 1.0);
}
