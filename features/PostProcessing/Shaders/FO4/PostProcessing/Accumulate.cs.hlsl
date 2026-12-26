#include "PostProcessing/CODBloom/bloom.cs.hlsl"

// Keep the source level separate so DX11 only needs typed UAV stores.
[numthreads(8, 8, 1)] void main(uint2 tid : SV_DispatchThreadID) {
	uint2 dims;
	RWTexBloomOut.GetDimensions(dims.x, dims.y);
	if (any(tid >= dims))
		return;
	float2 px = rcp(float2(dims));
	float3 coarse = UpsampleCOD(TexBloomIn, (tid + 0.5) * px, px * UpsampleRadius).rgb;
	RWTexBloomOut[tid] = float4(TexColor[tid].rgb * CurrentMipMult + coarse * UpsampleMult, 1);
}
