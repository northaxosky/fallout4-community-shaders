#include "FO4/Effects11/ColorCorrection.hlsli"

RWTexture2D<float4> OutputTexture : register(u0);

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {
	uint width, height;
	OutputTexture.GetDimensions(width, height);
	if (id.x < width && id.y < height)
		OutputTexture[id.xy] = CorrectColor(OutputTexture[id.xy], id.xy);
}
