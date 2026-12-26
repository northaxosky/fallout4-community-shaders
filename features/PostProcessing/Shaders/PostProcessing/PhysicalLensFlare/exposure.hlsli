#ifndef PHYSICAL_LENS_EXPOSURE
#define PHYSICAL_LENS_EXPOSURE
#include "PostProcessing/PhysicalLensFlare/optics.hlsli"
#include "FO4/CinematicExposure.hlsli"
#include "FO4/PostProcessing/Exposure.hlsli"

StructuredBuffer<float> ExposureAdaptation : register(t5);
cbuffer ExposureParameters : register(b1)
{
	float2 ExposureArea, ExposureRange;
	float ExposureLerp, ExposureCompensation, UnusedStart, UnusedMax;
	float UnusedStrength, ExposureTarget;
	float2 ExposurePadding;
};

// The deferred context borrows the cinematic draw's one-texel average,
// image-space controls, local settings and extended meter. Keep b1 at the
// original three rows for the shared path without FO4's additional inputs.
Texture2D<float4> LensAverage : register(t7);
cbuffer LensCinematic : register(b3)
{
	float3 LensParam : packoffset(c1);
};
cbuffer LensLocal : register(b8)
{
	float LensManual : packoffset(c0.x);
	uint LensInputWidth : packoffset(c3.x);
};
cbuffer LensMeter : register(b9)
{
	float LensStrength : packoffset(c3.x);
	float LensImageSpace : packoffset(c3.y);
};

float VisibilityExposure()
{
	uint width, height;
	LensAverage.GetDimensions(width, height);
	if (width == 1 && height == 1) {
		float exposure = CinematicExposure(LensAverage.Load(int3(0, 0, 0)).x, LensParam);
		if (AutoExposureEnabled > 0) {
			float unused;
			exposure = MeterExposure(exposure, LensParam, ExposureAdaptation[0], ExposureRange, ExposureTarget,
			                         ExposureCompensation, LensStrength, LensImageSpace, unused);
		} else if (LensInputWidth > 0)
			exposure = LensManual;
		return exposure * ExposureDecode;
	}

	float exposure = ManualExposure;
	if (AutoExposureEnabled > 0)
		exposure = ExposureTarget * ExposureCompensation / clamp(ExposureAdaptation[0], ExposureRange.x, ExposureRange.y);
	return exposure * ExposureDecode;
}

#endif
