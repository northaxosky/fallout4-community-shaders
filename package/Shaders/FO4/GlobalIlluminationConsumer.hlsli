#ifndef FO4_GLOBAL_ILLUMINATION_CONSUMER
#define FO4_GLOBAL_ILLUMINATION_CONSUMER

// A vanilla indirect term: zero while raytraced global illumination supplies it.
#ifdef RTGI
#	include "FO4/FO4ShaderData.hlsli"
namespace GlobalIllumination
{
	bool IsTraced()
	{
		return FO4SharedData::EnabledGlobalIllumination != 0;
	}
}
#	define FO4_VANILLA_INDIRECT(light) (GlobalIllumination::IsTraced() ? 0.0 : (light))
#else
#	define FO4_VANILLA_INDIRECT(light) (light)
#endif
#endif
