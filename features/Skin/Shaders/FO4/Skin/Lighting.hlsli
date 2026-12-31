#ifndef FO4_SKIN_LIGHTING_HLSLI
#define FO4_SKIN_LIGHTING_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "FO4/SkinMaterial.hlsli"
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
		float ao;  // of indirect light alone
		float diffuseAO;
		float thickness;
		float transmissionDepth;
		float transmission;  // 0 without a thickness map
	};

	// Lighting.hlsl:2633-2653,3101-3105. MRT3: x gloss, y specular, w class.
	Surface Decode(float2 a_pixelPosition, float4 a_material, float3 a_normal, float3 a_viewDirection)
	{
		Surface surface = (Surface)0;
		surface.active = FO4GBufferViews::UsesSkinModel(a_material.w);
		[branch] if (surface.active)
		{
			const int3 texel = int3(int2(a_pixelPosition), 0);
			// x fuzz mask, y translucency, z set for a controls map, w record id.
			float4 masks = FO4GBufferViews::F0.Load(texel);
			const uint record = PrepassRecordId::Unpack(masks.w);
			const SharedData::SkinData skin = Settings(record);
			surface.ao = 1.0;
			surface.diffuseAO = 1.0;
			[branch] if (PrepassRecordId::IsSkin(record))
			{
				surface.ao = FO4GBufferViews::Aux.Load(texel).z;
				surface.diffuseAO = saturate(Skin::DiffuseAO(FO4GBufferViews::Albedo.Load(texel).xyz, surface.ao));
			}
			else masks = float4(1.0, 0.0, 0.0, 0.0);
			const bool controls = masks.z > 0.5;
			const float normalDotView = dot(a_normal, a_viewDirection);
			surface.normal = a_normal;
			surface.lobes.Roughness = Skin::TextureRoughness(skin.skinParams.x, skin.skinParams.z, a_material.x - MeanGloss);
			surface.lobes.RoughnessSecondary = skin.skinParams.y;
			[flatten] if (controls)
			{
				surface.lobes.Roughness = (1.0 - a_material.x) * skin.physicalParams.x;
				surface.lobes.RoughnessSecondary = (1.0 - a_material.x) * skin.physicalParams.y;
			}
			surface.lobes.SecondarySpecIntensity = skin.skinParams2.x;
			Skin::AddEdgeRoughness(surface.lobes, saturate(normalDotView), skin.fuzzParams.w);
			surface.lobes.F0 = Skin::SpecularF0(controls, a_material.y, skin.physicalParams.z, skin.skinParams2.z);
			surface.lobes.SpecularEnergyCompensation = Skin::SpecularEnergyCompensation(surface.lobes, saturate(abs(normalDotView) + EPSILON_DOT_CLAMP));
			surface.lobes.FuzzWeight = skin.fuzzParams.x * masks.x;
			surface.lobes.FuzzRoughness = skin.fuzzParams.y;
			surface.lobes.FuzzColor = skin.fuzzParams.zzz;
			surface.thickness = 1.0 - masks.y;
			surface.transmissionDepth = max(skin.sssParams.y, 1e-4);
			surface.transmission = masks.y > 0.0 ? skin.sssParams.x * skin.sssParams.w : 0.0;
		}
		return surface;
	}

	// FO4: x pi matches legacy Lambert, as on TruePBR. a_lightColor is shadowed.
	void Direct(Surface a_surface, float3 a_viewDirection, float3 a_lightDirection, float3 a_lightColor, float a_softShadow, bool a_hasSpecular, float2 a_disk,
		out float3 a_diffuse, out float3 a_specular)
	{
		Skin::DirectLight(a_surface.lobes, a_surface.normal, a_viewDirection, a_lightDirection, normalize(a_viewDirection + a_lightDirection),
			a_lightColor * Math::PI, a_disk, a_diffuse, a_specular);
		a_specular = a_hasSpecular ? a_specular : 0.0;
		// Skin.hlsli:65-74; the composite applies the base color.
		[branch] if (a_surface.transmission > 0.0)
			a_diffuse += Skin::SSSSTransmittance(0.0, a_surface.transmissionDepth, dot(a_surface.normal, a_lightDirection), a_surface.thickness, a_disk) *
		                 a_surface.transmission * a_softShadow * a_lightColor * Math::PI;
	}

	// FO4: the composite applies the base color, so diffuse takes its AO after.
	void Indirect(Surface a_surface, float3 a_viewDirection, out float3 a_diffuse, out float3 a_specular)
	{
		const float normalDotView = saturate(dot(a_surface.normal, a_viewDirection));
		float3 unused;
		Skin::IndirectLight(a_surface.lobes, 1.0, 1.0, normalDotView, 1.0, a_diffuse, unused);
		Skin::IndirectLight(a_surface.lobes, 1.0, a_surface.ao, normalDotView, 1.0, unused, a_specular);
		a_diffuse *= a_surface.diffuseAO;
	}

	float3 AmbientThroughput(Surface a_surface, float3 a_viewDirection)
	{
		float3 throughput, reflectance;
		Indirect(a_surface, a_viewDirection, throughput, reflectance);
		return throughput;
	}
}
#endif
