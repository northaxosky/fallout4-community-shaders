// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 northaxosky
Texture2D<float> InputDepth : register(t0);
Texture2D<float2> InputMotion : register(t1);
Texture2D<float4> InputPreAlphaColor : register(t2);
Texture2D<float4> InputPostAlphaColor : register(t3);
RWTexture2D<float> OutputDepth : register(u0);
RWTexture2D<float2> OutputMotion : register(u1);

cbuffer CopyDimensions : register(b0)
{
	uint2 RenderSize;
	uint2 OutputSize;
	uint UseAlphaConditioning;
	uint3 Padding;
};

[numthreads(8, 8, 1)] void main(uint3 dispatchThreadID : SV_DispatchThreadID) {
	uint2 pixel = dispatchThreadID.xy;
	if (any(pixel >= OutputSize))
		return;

	uint2 inputSize;
	uint2 motionSize;
	InputDepth.GetDimensions(inputSize.x, inputSize.y);
	InputMotion.GetDimensions(motionSize.x, motionSize.y);
	const bool valid =
		all(pixel < RenderSize) && all(pixel < inputSize) && all(pixel < motionSize);
	const float depth = valid ? InputDepth.Load(int3(pixel, 0)) : 1.0;
	float2 motion = valid ? InputMotion.Load(int3(pixel, 0)) : 0.0;

	// Clear glass keeps the motion behind it; reticles and flashes hold still.
	bool alphaDominates = false;
	if (valid && UseAlphaConditioning != 0) {
		const float3 preAlpha = InputPreAlphaColor.Load(int3(pixel, 0)).rgb;
		const float3 postAlpha = InputPostAlphaColor.Load(int3(pixel, 0)).rgb;
		alphaDominates = any(abs(postAlpha - preAlpha) > 0.5 * max(preAlpha, postAlpha));
	}

	OutputDepth[pixel] = valid ? (alphaDominates ? min(depth, 0.1) : depth) : 1.0;
	OutputMotion[pixel] = valid && !alphaDominates ? motion : 0.0;
}
