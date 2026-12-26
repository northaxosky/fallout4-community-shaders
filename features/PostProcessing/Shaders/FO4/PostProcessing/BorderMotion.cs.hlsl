#include "FO4/PostProcessing/Border.hlsli"

Texture2D<float4> PipboyMask : register(t3);
SamplerState PipboyMaskSampler : register(s3);
RWTexture2D<float2> MotionTexture : register(u0);

cbuffer BorderMotion : register(b1)
{
	float4 BufferDim;
};

[numthreads(8, 8, 1)] void main(uint3 tid : SV_DispatchThreadID) {
	if (any(tid.xy >= uint2(BufferDim.xy)))
		return;

	// Motion is captured before upscale. Match the ISHDR pixel at its projected centre.
	float2 uv = (tid.xy + 0.5) * BufferDim.zw;
	if (any(uint2(BufferDim.xy) != DepthSize))
		uv = (floor(uv * DepthSize) + 0.5) / DepthSize;

	[branch] if (!BorderPixel(uv))
		return;
	float materialClass = PipboyMask.SampleLevel(PipboyMaskSampler, uv, 0).w;
	if (abs(materialClass * 255.0 - 4.0) < 0.25)
		return;
	MotionTexture[tid.xy] = 0;
}
