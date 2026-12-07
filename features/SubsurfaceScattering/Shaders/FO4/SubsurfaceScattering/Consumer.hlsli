#ifndef FO4_SSS_CONSUMER
#define FO4_SSS_CONSUMER

#include "FO4/Depth.hlsli"

namespace SubsurfaceScattering
{
	// FO4: set after SSS blurred this frame; otherwise the stock skin blur runs.
	cbuffer Consumer : register(b9)
	{
		bool Produced;
		// FO4: the INI turned native SSS off; SSS forces its passes on for the hook.
		bool NativeDisabled;
		uint2 pad;
	};
}

// FO4: skip stock blur where SSS ran (not first person) or the INI is off.
#define FO4_SSS_IF_SCATTERED(rawDepth, statement) [branch] if (SubsurfaceScattering::NativeDisabled || (SubsurfaceScattering::Produced && !FO4Depth::IsFirstPerson(rawDepth))) statement
#endif
