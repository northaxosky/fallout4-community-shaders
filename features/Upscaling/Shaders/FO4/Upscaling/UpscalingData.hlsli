// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FO4_UPSCALING_UPSCALING_DATA_HLSLI
#define FO4_UPSCALING_UPSCALING_DATA_HLSLI

cbuffer UpscalingData : register(b0)
{
	float2 TrueSamplingDim;
	float2 Jitter;
};

uint2 NearestSourceTexel(float2 position, float2 allocation)
{
	return min(uint2(position * (TrueSamplingDim / allocation)), uint2(TrueSamplingDim) - 1);
}

#endif
