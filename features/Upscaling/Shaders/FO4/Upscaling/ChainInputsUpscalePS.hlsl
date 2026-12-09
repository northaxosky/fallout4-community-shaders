// SPDX-License-Identifier: GPL-3.0-or-later

#include "FO4/Upscaling/UpscalingData.hlsli"

struct PS_INPUT
{
	float4 Position: SV_POSITION;
	float2 TexCoord: TEXCOORD;
};

Texture2D<float2> MotionVectors : register(t0);
Texture2D<float4> PipboyMask : register(t1);
Texture2D<float4> VatsMask : register(t2);

struct PS_OUTPUT
{
	float2 MotionVectors: SV_Target0;
	float4 PipboyMask: SV_Target1;
	float4 VatsMask: SV_Target2;
};

PS_OUTPUT main(PS_INPUT input)
{
	uint width;
	uint height;
	MotionVectors.GetDimensions(width, height);
	// Nearest keeps the Pip-Boy class ids, VATS coverage and velocities unblended.
	const uint2 source = NearestSourceTexel(input.Position.xy, float2(width, height));

	PS_OUTPUT psout;
	psout.MotionVectors = MotionVectors[source];
	psout.PipboyMask = PipboyMask[source];
	psout.VatsMask = VatsMask[source];
	return psout;
}
