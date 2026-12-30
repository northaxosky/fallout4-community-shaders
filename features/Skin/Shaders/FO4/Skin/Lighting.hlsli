#ifndef FO4_SKIN_LIGHTING_HLSLI
#define FO4_SKIN_LIGHTING_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "Skin/SkinShading.hlsli"

namespace FO4Skin
{
	// FO4: vanilla skin gloss averages 0.3, where Skyrim's map is near zero.
	static const float MeanGloss = 0.3;

	struct Surface
	{
		bool active;
		float3 normal;
		Skin::Lobes lobes;
	};

	// Lighting.hlsl:2633-2653,3101-3105. a_material is MRT3: x gloss, w class.
	Surface Decode(float4 a_material, float3 a_normal, float3 a_viewDirection)
	{
		Surface surface = (Surface)0;
		surface.active = FO4GBufferViews::UsesSkinModel(a_material.w);
		[branch] if (surface.active)
		{
			const SharedData::SkinData skin = SharedData::skinData;
			const float normalDotView = dot(a_normal, a_viewDirection);
			surface.normal = a_normal;
			surface.lobes.Roughness = Skin::TextureRoughness(skin.skinParams.x, skin.skinParams.z, a_material.x - MeanGloss);
			surface.lobes.RoughnessSecondary = skin.skinParams.y;
			surface.lobes.SecondarySpecIntensity = skin.skinParams2.x;
			Skin::AddEdgeRoughness(surface.lobes, saturate(normalDotView), skin.fuzzParams.w);
			surface.lobes.F0 = Skin::SpecularF0(false, 0.0, 0.0, skin.skinParams2.z);
			surface.lobes.SpecularEnergyCompensation = Skin::SpecularEnergyCompensation(surface.lobes, saturate(abs(normalDotView) + EPSILON_DOT_CLAMP));
			surface.lobes.FuzzWeight = skin.fuzzParams.x;
			surface.lobes.FuzzRoughness = skin.fuzzParams.y;
			surface.lobes.FuzzColor = skin.fuzzParams.zzz;
		}
		return surface;
	}

	// FO4: x pi matches legacy Lambert, as on TruePBR.
	void Direct(Surface a_surface, float3 a_viewDirection, float3 a_lightDirection, float3 a_lightColor, bool a_hasSpecular, float2 a_disk,
		out float3 a_diffuse, out float3 a_specular)
	{
		Skin::DirectLight(a_surface.lobes, a_surface.normal, a_viewDirection, a_lightDirection, normalize(a_viewDirection + a_lightDirection),
			a_lightColor * Math::PI, a_disk, a_diffuse, a_specular);
		a_specular = a_hasSpecular ? a_specular : 0.0;
	}

	// FO4: the composite applies the base color; skin has no AO here.
	void Indirect(Surface a_surface, float3 a_viewDirection, out float3 a_diffuse, out float3 a_specular)
	{
		Skin::IndirectLight(a_surface.lobes, 1.0, 1.0, saturate(dot(a_surface.normal, a_viewDirection)), 1.0, a_diffuse, a_specular);
	}

	float3 AmbientThroughput(Surface a_surface, float3 a_viewDirection)
	{
		float3 throughput, reflectance;
		Indirect(a_surface, a_viewDirection, throughput, reflectance);
		return throughput;
	}
}
#endif
