// A clamp sampler stops at the allocation edge, not the scaled viewport.
// Extend the last active texels in a private copy. Keep the game's UV scale.
Texture2D<float4> SourceTexture : register(t0);

cbuffer PadBloomParams : register(b1)
{
	float2 BloomEdge;
};

float4 main(float4 position : SV_POSITION, float2 txcoord0 : TEXCOORD0) : SV_TARGET
{
	const uint2 xy = min(uint2(position.xy), uint2(BloomEdge));
	return SourceTexture.Load(int3(xy, 0));
}
