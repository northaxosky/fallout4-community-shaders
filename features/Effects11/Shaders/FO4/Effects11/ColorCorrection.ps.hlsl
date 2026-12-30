#include "FO4/Effects11/ColorCorrection.hlsli"

Texture2D<float4> SourceTexture : register(t0);

float4 main(float4 position : SV_POSITION) : SV_TARGET
{
	uint2 pixel = uint2(position.xy);
	return CorrectColor(SourceTexture.Load(int3(pixel, 0)), pixel);
}
