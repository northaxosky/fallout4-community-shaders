#ifndef FO4_WETNESS_RAIN
#define FO4_WETNESS_RAIN

#include "FO4/FO4ShaderData.hlsli"
#ifdef SKYLIGHTING
#	include "FO4/SkylightingProbes.hlsli"
#endif

namespace FO4Wetness
{
	// Upstream's wetnessOcclusion: probe sky visibility straight up.
	float Occlusion(float3 positionWS, float3 normalWS)
	{
#ifdef SKYLIGHTING
		[branch] if (FO4SharedData::EnabledSkylighting != 0) return saturate(SphericalHarmonics::Unproject(Skylighting::SampleProbes(positionWS, normalWS), float3(0.0, 0.0, 1.0)));
#endif
		return 1.0;
	}

	// Water never reflects into itself, so ripples stop at the horizon.
	float3 AboveHorizon(float3 normal, float3 surfaceNormal, float3 view)
	{
		float3 reflected = reflect(-view, normal);
		reflected = normalize(reflected + surfaceNormal * max(0.05 - dot(reflected, surfaceNormal), 0.0));
		return normalize(view + reflected);
	}
}

#endif
