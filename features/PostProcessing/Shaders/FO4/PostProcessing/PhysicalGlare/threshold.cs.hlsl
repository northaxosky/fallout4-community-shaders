#include "Common/PreExposure.hlsli"
#include "FO4/PostProcessing/Radiance.hlsli"
// Physical Glare — Threshold extraction and zero-padded downsampling
// Community Shaders / Post Processing — Author: Jiaye, 2026
//
// Per-channel luminance thresholding: pixels below the threshold are
// discarded; the remainder is placed into the center [P, 1−P) region of
// the N×N FFT texture.  The surrounding border remains zero, providing
// spatial padding to suppress FFT circular convolution wrap-around
// artefacts [1, section 2.5].  P is controlled by PaddingRatio.
//
// References:
//   [1] Delavennat (2021), Physically-based Real-time Glare, LiU.

RWTexture2D<float2> RWTexFFT_R : register(u0);
RWTexture2D<float2> RWTexFFT_G : register(u1);
RWTexture2D<float2> RWTexFFT_B : register(u2);

Texture2D<float4> TexColor : register(t0);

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
};

[numthreads(8, 8, 1)] void CS_Threshold(uint2 tid : SV_DispatchThreadID) {
	if (tid.x >= FFTResolution || tid.y >= FFTResolution)
		return;

	// Zero-padding [1, section 2.5]:
	// Scene is placed in the centre region of the N×N FFT texture.
	// PaddingRatio controls border width per side that absorbs convolution
	// overflow:  0.25 = 50% effective (default in [1]), 0.1 = 80%, 0 = none.
	uint padding = uint(float(FFTResolution) * PaddingRatio);
	uint sceneSize = FFTResolution - 2 * padding;

	if (tid.x >= padding && tid.x < padding + sceneSize &&
		tid.y >= padding && tid.y < padding + sceneSize) {
		// Threshold each source pixel before reducing. Work in integer
		// subpixels so adjacent cells partition every source pixel exactly.
		uint2 extent = uint2(ScreenWidth, ScreenHeight);
		uint2 start = (tid - padding) * extent;
		uint2 end = start + extent;
		uint2 first = start / sceneSize;
		uint2 limit = (end + sceneSize - 1) / sceneSize;
		float3 cutoff = PreExposure::Encode(Threshold);
		float3 extracted = 0;
		[loop] for (uint y = first.y; y < limit.y; ++y)
		{
			[loop] for (uint x = first.x; x < limit.x; ++x)
			{
				uint2 p = uint2(x, y);
				uint2 overlap = min(end, (p + 1) * sceneSize) - max(start, p * sceneSize);
				extracted += max(0, FiniteRadiance(TexColor[p].rgb) - cutoff) * float(overlap.x * overlap.y);
			}
		}
		extracted /= float(extent.x * extent.y);

		RWTexFFT_R[tid] = float2(extracted.r, 0);
		RWTexFFT_G[tid] = float2(extracted.g, 0);
		RWTexFFT_B[tid] = float2(extracted.b, 0);
	} else {
		// Zero-padded border — absorbs convolution overflow
		RWTexFFT_R[tid] = float2(0, 0);
		RWTexFFT_G[tid] = float2(0, 0);
		RWTexFFT_B[tid] = float2(0, 0);
	}
}
