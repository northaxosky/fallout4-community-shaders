#ifndef FO4_HAIR_SPECULAR_PREPASS_HLSLI
#define FO4_HAIR_SPECULAR_PREPASS_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "Hair/HairShading.hlsli"

namespace FO4Hair
{
	Texture2D<float> TexTangentShift : register(t73);

	// FO4: lighting has no mesh UV, so the stored strand carries the shift.
	float3 OrientStrand(float3 a_direction, float3 a_normal, float2 a_uv, SamplerState a_sampler)
	{
		[branch] if (SharedData::hairSpecularSettings.Enabled == 0) return a_direction;
		float3 strand = Hair::ReorientTangent(normalize(a_direction), a_normal);
		[branch] if (SharedData::hairSpecularSettings.EnableTangentShift != 0)
		{
			const float shift = TexTangentShift.SampleLevel(a_sampler, a_uv, 0).x - 0.5;
			strand = Hair::ShiftTangent(strand, a_normal, shift);
		}
		return strand;
	}

	// FO4: hair without a gradient has no strand texel; 1 leaves it unmasked.
	float StrandMask(float a_mask)
	{
		return SharedData::hairSpecularSettings.Enabled != 0 ? 1.0 : a_mask;
	}
}
#endif
