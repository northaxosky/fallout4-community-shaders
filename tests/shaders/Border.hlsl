#include "FO4/PostProcessing/Border.hlsli"

Texture2D<float4> Scene : register(t0);
RWTexture2D<float4> Output : register(u0);

[numthreads(8, 8, 1)] void main(uint3 thread : SV_DispatchThreadID) {
	if (any(thread.xy >= DepthSize))
		return;
	float3 color;
	bool replaced = ScreenPixel((thread.xy + 0.5) / DepthSize, color);
	Output[thread.xy] = replaced ? float4(color, 1) : Scene[thread.xy];
}
