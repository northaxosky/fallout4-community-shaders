#ifndef FO4_SKIN_PREPASS_HLSLI
#define FO4_SKIN_PREPASS_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/SkinSwitch.hlsli"
#include "Skin/SkinShading.hlsli"

namespace FO4Skin
{
	Texture2D<float4> TexSkinDetailNormal : register(t74);
	SamplerState DetailSampler : register(s15);

	bool HasDetail()
	{
		return Enabled() && SharedData::skinData.skinDetailParams.w > 0.0;
	}

	float3 BaseColor(float3 a_color)
	{
		return Enabled() ? a_color * SharedData::skinData.skinParams2.w : a_color;
	}

	// Lighting.hlsl:2214-2222. The shipped BC5 map has no z, and alpha 1.
	float3 DetailNormal(float2 a_uv, bool a_face, SamplerState a_maskSampler)
	{
		const float4 params = SharedData::skinData.skinDetailParams;
		const float tiling = a_face ? params.x / params.y : params.x;
		const float2 detail = SAMPLE_MATERIAL(TexSkinDetailNormal, DetailSampler, a_uv * tiling).xy * 2.0 - 1.0;
		const float weight = params.z * SAMPLE_MATERIAL(TexSkinDetailNormal, a_maskSampler, a_uv).w;
		return normalize(float3(detail * weight, max(sqrt(saturate(1.0 - dot(detail, detail))), 1e-4)));
	}

	// Back faces store a negative z.
	void ApplyDetail(inout float3 a_tangentNormal, float2 a_uv, bool a_face, SamplerState a_maskSampler)
	{
		[branch] if (HasDetail())
		{
			const float side = a_tangentNormal.z < 0.0 ? -1.0 : 1.0;
			const float3 base = normalize(float3(a_tangentNormal.xy, a_tangentNormal.z * side));
			a_tangentNormal = normalize(ReorientNormal(base, DetailNormal(a_uv, a_face, a_maskSampler))) * float3(1.0, 1.0, side);
		}
	}

	// Model-space normals have no tangent frame, so the position supplies one.
	void ApplyDetail(inout float3 a_normal, float3x3 a_worldToShading, float3x3 a_shadingToWorld, float3 a_positionWS, float2 a_uv, bool a_face, SamplerState a_maskSampler)
	{
		[branch] if (HasDetail())
		{
			const float3x3 basis = Skin::SurfaceBasis(a_positionWS, normalize(mul(a_shadingToWorld, a_normal)), a_uv);
			a_normal = mul(a_worldToShading, normalize(mul(DetailNormal(a_uv, a_face, a_maskSampler), basis)));
		}
	}
}
#endif
