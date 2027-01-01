#include "FO4/PostProcessing/Grading.hlsli"

SamplerState LinearClamp : register(s0);
RWTexture2D<float4> Result : register(u0);

[numthreads(1, 1, 1)] void main() {
	Result[uint2(0, 0)] = float4(ExternalGrade(float3(0.25, 0.5, 0.75), LinearClamp), 1);
}
