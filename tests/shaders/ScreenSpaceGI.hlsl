#include "Common/DeferredContracts.hlsli"
#include "FO4/ScreenSpaceGIConsumer.hlsli"

float main(float4 position : SV_Position) : SV_Target0
{
	return ScreenSpaceGI::FilteredOcclusion(int3(int2(position.xy), 0));
}
