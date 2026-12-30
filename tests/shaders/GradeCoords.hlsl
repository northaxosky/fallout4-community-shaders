#ifdef REFERENCE
#	include "PostProcessing/ColorGrading/Apply.hlsli"
#else
#	include "FO4/PostProcessing/ColorGrading/Apply.hlsli"
#	include "FO4/PostProcessing/Grading.hlsli"
#endif

Texture2D<float4> Chart : register(t0);

float4 main(float4 position : SV_Position) : SV_Target
{
	float3 color = Chart[uint2(position.xy)].rgb;
#ifdef REFERENCE
	float3 code = LinearToLog(color + LogToLinear(0));
	return float4(code * ((LUT_SIZE - 1.0) / LUT_SIZE) + (0.5 / LUT_SIZE), 1);
#else
	return float4(EncodeGrade(color), 1);
#endif
}
