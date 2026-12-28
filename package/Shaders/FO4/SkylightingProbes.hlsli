#ifndef FO4_SKYLIGHTING_PROBES
#define FO4_SKYLIGHTING_PROBES

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/SunShadowFamilies.hlsli"

#ifdef SKYLIGHTING
// FO4: directional families with sun lobes read visibility at t53.
#	if defined(FO4_SUN_SHADOWED_FAMILY) || (defined(DIRECTIONAL) && defined(BSDFLIGHT_PS_UNSHADOWED))
#		define SKYLIGHTING_SHADOW_VIS
#	endif
// FO4: pixel and compute lighting read the probe array at the same slot.
#	define SKYLIGHTING_PROBE_REGISTER t50
// FO4: compute lighting reads coverage too; upstream names only PS slots.
#	define SKYLIGHTING_COVERAGE_REGISTER t51
#	define SKYLIGHTING_ZENITH_REGISTER t52
#	include "Common/Color.hlsli"
#	include "Skylighting/Skylighting.hlsli"

namespace Skylighting
{
	// FO4: one receiver per invocation; later calls reuse its sample.
	static bool ProbesSampled = false;
	static sh2 ProbesSH = 0;

	sh2 SampleProbes(float3 positionMS, float3 normalWS)
	{
		[branch] if (!ProbesSampled)
		{
#	ifdef SKYLIGHTING_SHADOW_VIS
			// FO4: SampleShadowVisibility runs first and fills this cache when unclamped.
			float unusedVisibility;
			ProbesSH = Sample(positionMS, normalWS, unusedVisibility, false);
#	else
			ProbesSH = Sample(positionMS, normalWS);
#	endif
			ProbesSampled = true;
		}
		return ProbesSH;
	}
}
#endif
#endif
