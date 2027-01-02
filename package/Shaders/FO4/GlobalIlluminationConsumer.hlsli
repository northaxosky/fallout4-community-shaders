#ifndef FO4_GLOBAL_ILLUMINATION_CONSUMER
#define FO4_GLOBAL_ILLUMINATION_CONSUMER

#ifdef RTGI
#	include "FO4/Depth.hlsli"
#	include "FO4/FO4ShaderData.hlsli"
namespace GlobalIllumination
{
	// FO4: CERT skips the first-person depth range in the shared passes.
	static bool Traced = false;
}
#	define FO4_GI_SET_DEPTH(rawDepth) GlobalIllumination::Traced = FO4SharedData::EnabledGlobalIllumination != 0 && !FO4Depth::IsFirstPerson(rawDepth)
#	define FO4_VANILLA_INDIRECT(light) (GlobalIllumination::Traced ? 0.0 : (light))
#else
#	define FO4_GI_SET_DEPTH(rawDepth)
#	define FO4_VANILLA_INDIRECT(light) (light)
#endif
#endif
