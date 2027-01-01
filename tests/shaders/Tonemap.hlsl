#include "FO4/PostProcessing/GradeCurve.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
	return float4(SelectCurve(TexColor.Load(int3(position.xy, 0)).rgb), 1.0);
}
