// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) Skyrim Community Shaders contributors
// Ported from Skyrim Community Shaders.

#include "FO4/Upscaling/UpscaleVS.hlsl"

#if defined(PSHADER)
#	include "FO4/FO4ShaderData.hlsli"

typedef VS_OUTPUT PS_INPUT;

// Fallout 4's SAO derives camera-Z without a second output.
struct PS_OUTPUT
{
	float4 RefractionNormals: SV_TARGET0;
	float Depth: SV_Depth;
};

SamplerState LinearSampler : register(s0);

Texture2D<float4> RefractionNormals : register(t0);
Texture2D<float> DepthTex : register(t1);

cbuffer JitterCB : register(b0)
{
	float2 jitter;
	float2 TrueSamplingDim;
};

PS_OUTPUT main(PS_INPUT input)
{
	PS_OUTPUT psout;

	uint width;
	uint height;
	DepthTex.GetDimensions(width, height);
	const float2 allocationDimensions = float2(width, height);
	const float2 sourceScale = TrueSamplingDim / allocationDimensions;
	const float2 maxSourceUv = (TrueSamplingDim - 0.5f) / allocationDimensions;

	float2 originalUV = clamp(input.TexCoord * sourceScale, 0.0f, maxSourceUv);

	float2 uv = originalUV - (jitter * SharedData::BufferDim.zw);

	uv = clamp(uv, 0.0f, maxSourceUv);

	psout.RefractionNormals = RefractionNormals.SampleLevel(LinearSampler, uv, 0);
	psout.Depth = DepthTex.SampleLevel(LinearSampler, uv, 0);

	return psout;
}

#endif
