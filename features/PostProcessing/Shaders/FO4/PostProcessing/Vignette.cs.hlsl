#include "FO4/PostProcessing/Vignette.hlsli"

Texture2D<float4> Scene : register(t0);
RWTexture2D<float4> Output : register(u0);

cbuffer VignetteCB : register(b1)
{
	float4 Lens;
	float2 InverseSize;
};

[numthreads(8, 8, 1)] void main(uint3 tid : SV_DispatchThreadID) {
	uint2 size;
	Output.GetDimensions(size.x, size.y);
	if (any(tid.xy >= size))
		return;

	float2 uv = (float2(tid.xy) + 0.5) * InverseSize;
	Output[tid.xy] = float4(Scene[tid.xy].rgb * VignetteFactor(uv, Lens.xyz), 1.0);
}
