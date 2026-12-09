// SPDX-License-Identifier: GPL-3.0-or-later

#include "FO4/Upscaling/UpscalingData.hlsli"

struct PS_INPUT
{
	float4 Position: SV_POSITION;
	float2 TexCoord: TEXCOORD;
};

Texture2D<uint2> DepthStencil : register(t0);

void main(PS_INPUT input)
{
	uint width;
	uint height;
	DepthStencil.GetDimensions(width, height);
	// FO4 draws the mask as an unjittered stencil quad, so no jitter removal.
	if (DepthStencil[NearestSourceTexel(input.Position.xy, float2(width, height))].g != 255) {
		discard;
	}
}
