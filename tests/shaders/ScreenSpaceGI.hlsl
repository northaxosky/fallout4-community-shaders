#include "Common/DeferredContracts.hlsli"
#include "FO4/ScreenSpaceGIConsumer.hlsli"

float main(float4 position : SV_Position) : SV_Target0
{
	return ScreenSpaceGI::FilteredOcclusion(int3(int2(position.xy), 0));
}

float4 Composition(float4 position : SV_Position) : SV_Target0
{
	float3x3 basis = float3x3(1, 0, 0, 0, 1, 0, 0, 0, 1);
	float3 view = float3(0, 0, 1);
	float3 diffuse = ScreenSpaceGI::ComposeDiffuse(position.xy, view, basis, 0.5, 0.25, 0.125, 0);
	float3 specular = ScreenSpaceGI::ComposeSpecular(position.xy, basis, view, 0.75, 0.5, 0);
	return float4(ScreenSpaceGI::Visibility(position.xy), diffuse.x, specular.x, diffuse.z);
}

float4 AmountResponse(float4 position : SV_Position) : SV_Target0
{
	int3 texel = int3(int2(position.xy), 0);
	return float4(ScreenSpaceGI::Visibility(position.xy), ScreenSpaceGI::SurfaceVisibility(texel, 1.0),
		ScreenSpaceGI::SurfaceVisibility(texel, 0.8), ScreenSpaceGI::SurfaceVisibility(texel, 0.5));
}
