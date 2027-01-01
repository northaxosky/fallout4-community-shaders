#include "FO4/PostProcessing/GradeCurve.hlsli"

[numthreads(8, 8, 8)] void main(uint3 id : SV_DispatchThreadID) {
	float3 scene = LogToLinear(float3(id) / (LUT_SIZE - 1.0)) - LogToLinear(0.0);
	RWLUT[id] = float4(EvaluateGrade(scene), 1.0);
}
