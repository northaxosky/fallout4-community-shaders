#include "FO4/ScreenSpaceShadowConsumer.hlsli"

Texture2D<float4> TestDepth : register(t0);

float2 main(float4 position : SV_Position) : SV_Target0
{
	float2 input = TestDepth[uint2(4, 4)].xy;
	return FO4ScreenSpaceShadowVisibility(TestDepth, float3(4, 4, 0), input.x, input.y);
}
