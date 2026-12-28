#ifndef FO4_GBUFFER_HLSLI
#define FO4_GBUFFER_HLSLI

#include "Common/GBuffer.hlsli"
#include "FO4/SphereMapNormal.hlsli"

namespace FO4GBuffer
{
	// Native sphere-map XY is not upstream octahedral encoding.
	float3 DecodeViewNormal(float2 encoded)
	{
		float2 f = UnpackSphereMapXY(encoded);
		float lengthSquared = dot(f, f);
		return float3(f * sqrt(1.0 - lengthSquared * 0.25), lengthSquared * 0.5 - 1.0);
	}

	// Kept off the rim: past it, 8-bit rounding decodes as facing the viewer.
	float2 EncodeViewNormal(float3 normal)
	{
		const float2 f = normal.xy / sqrt(max(8.0 - 8.0 * normal.z, 1e-6));
		return f * min(1.0, 0.497 / max(length(f), 1e-6)) + 0.5;
	}
}
#endif
