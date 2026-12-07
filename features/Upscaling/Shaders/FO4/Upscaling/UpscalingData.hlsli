// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FO4_UPSCALING_UPSCALING_DATA_HLSLI
#define FO4_UPSCALING_UPSCALING_DATA_HLSLI

cbuffer UpscalingData : register(b0)
{
	float2 TrueSamplingDim;
	float2 Jitter;
};

#endif
