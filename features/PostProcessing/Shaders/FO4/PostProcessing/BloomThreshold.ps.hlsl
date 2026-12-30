#include "PostProcessing/CODBloom/bloom.ps.hlsl"

// Keep Skyrim's threshold on finite radiance. Reject NaN, infinity and
// negative channels before a bad luminance can contaminate every mip.
float4 main(FullscreenTriangleVSOutput input) : SV_Target
{
	float3 scene = TexColor[uint2(input.Position.xy)].rgb;
	scene = asuint(scene) < 0x7f800000u ? scene : 0.0;
	return float4(ThresholdColor(scene, PreExposure::Encode(Threshold)), 1);
}
