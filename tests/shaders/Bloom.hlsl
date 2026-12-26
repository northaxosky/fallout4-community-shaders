#include "FO4/PostProcessing/Bloom.hlsli"
#include "PostProcessing/fullscreen.hlsli"

cbuffer CompositeCB : register(b3)
{
	float Radius : packoffset(c2.x);
	float Intensity : packoffset(c2.y);
};

float4 main(FullscreenTriangleVSOutput input) : SV_Target0
{
	return float4(SamplePostBloom(input.TexCoord, fwidth(input.TexCoord), Radius, Intensity), 1);
}
