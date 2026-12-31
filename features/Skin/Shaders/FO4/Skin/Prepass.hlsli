#ifndef FO4_SKIN_PREPASS_HLSLI
#define FO4_SKIN_PREPASS_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/PrepassLane.h"
#include "FO4/SkinMaterial.hlsli"
#include "Skin/SkinShading.hlsli"

namespace FO4Skin
{
	Texture2D<float4> TexSkinDetailNormal : register(t74);
	SamplerState DetailSampler : register(s15);
	// x sweat, y water, z actor height, w submerged height; slot 0 is dry.
	StructuredBuffer<float4> ActorWetness : register(t75);

	// The draw's settings; the common ones without a record.
	static SharedData::SkinData Material = SharedData::skinData;
	// Tangent normal and wet response mask of the wet map.
	static float4 WetMap = float4(0.0, 0.0, 1.0, 1.0);

#if defined(FO4_SKIN)
	// The record textures and their bits in PrepassFeatureLane.w.
	Texture2D<float4> TexControls : register(t4);
	Texture2D<float4> TexWet : register(t5);
	Texture2D<float4> TexDetail : register(t6);
	Texture2D<float4> TexThickness : register(t7);

	static const uint ControlsBit = 1;
	static const uint WetBit = 2;
	static const uint DetailBit = 4;
	static const uint ThicknessBit = 8;

	static uint Record = 0;
	static uint Textures = 0;
	// Roughness, fuzz mask, ambient occlusion, specular.
	static float4 Controls = 1.0;
	static float Translucency = 0.0;

	// a_lane is PrepassFeatureLane; the maps share the diffuse map's UV.
	void LoadMaterial(uint4 a_lane, float2 a_uv, SamplerState a_sampler)
	{
		[branch] if (Enabled() && PrepassRecordId::IsSkin(a_lane.y))
		{
			Record = a_lane.y;
			Textures = a_lane.w;
			Material = Settings(Record);
			[branch] if ((Textures & ControlsBit) != 0)
				Controls = SAMPLE_MATERIAL(TexControls, a_sampler, a_uv);
			[branch] if ((Textures & WetBit) != 0)
			{
				WetMap = SAMPLE_MATERIAL(TexWet, a_sampler, a_uv);
				WetMap.xyz = WetMap.xyz * 2.0 - 1.0;
			}
			[branch] if ((Textures & ThicknessBit) != 0)
				Translucency = SAMPLE_MATERIAL(TexThickness, a_sampler, a_uv).x;
		}
	}

	// Writes what the light passes cannot read from the row; b marks a controls map.
	void StoreMaterial(inout float4 a_material, inout float4 a_aux, inout float4 a_record)
	{
		[branch] if (Record != 0)
		{
			const bool controls = (Textures & ControlsBit) != 0;
			a_record = float4(Controls.y, Translucency, controls ? 1.0 : 0.0, PrepassRecordId::Pack(Record));
			a_aux.z = Controls.z;
			// The map replaces the vanilla gloss and specular.
			a_material.xy = controls ? float2(1.0 - Controls.x, Controls.w) : a_material.xy;
		}
	}
#endif

	bool HasDetail()
	{
		return Enabled() && Material.skinDetailParams.w > 0.0;
	}

	float3 BaseColor(float3 a_color)
	{
		return Enabled() ? a_color * Material.skinParams2.w : a_color;
	}

	// xy, and the region mask in z: the file's detail map or the shipped one.
	float3 SampleDetail(float2 a_uv, float2 a_tiledUv, SamplerState a_maskSampler)
	{
#if defined(FO4_SKIN)
		[branch] if ((Textures & DetailBit) != 0) return float3(SAMPLE_MATERIAL(TexDetail, DetailSampler, a_tiledUv).xy, SAMPLE_MATERIAL(TexDetail, a_maskSampler, a_uv).w);
#endif
		return float3(SAMPLE_MATERIAL(TexSkinDetailNormal, DetailSampler, a_tiledUv).xy, SAMPLE_MATERIAL(TexSkinDetailNormal, a_maskSampler, a_uv).w);
	}

	// Lighting.hlsl:2214-2222. A BC5 map has no z, and alpha 1.
	float3 DetailNormal(float2 a_uv, bool a_face, SamplerState a_maskSampler)
	{
		const float4 params = Material.skinDetailParams;
		const float tiling = a_face ? params.x / params.y : params.x;
		const float3 map = SampleDetail(a_uv, a_uv * tiling, a_maskSampler);
		const float2 detail = map.xy * 2.0 - 1.0;
		const float weight = params.z * map.z;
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

	// Sweat and water. FO4: the slot is baked per draw; the rows change per frame.
	float2 GetActorWetness(uint a_lane, float a_height, float3 a_normal)
	{
#if defined(FO4_SKIN)
		static const bool sheltersUpward = false;
#else
		static const bool sheltersUpward = true;
#endif
		return Skin::GetWetness(ActorWetness[a_lane >> PrepassLaneActor::SlotShift], a_height, a_normal, sheltersUpward);
	}

	// Lighting.hlsl:2820-2830, for the clothes and hair of a wet actor.
	float MeshWetness(float2 a_actorWetness, bool a_hair)
	{
		const float wetness = clamp(a_actorWetness.x + a_actorWetness.y, 0.0, 2.0);
		return min(a_hair ? SharedData::skinData.skinParams2.y + wetness : wetness, 1.0);
	}

	// Without a wetness map its mask is 1.
	float WetResponse()
	{
		return saturate(Material.physicalParams.w * WetMap.w);
	}

	// Lighting.hlsl:2195-2201.
	float Droplets(float2 a_uv, bool a_face, float2 a_actorWetness)
	{
		const SharedData::SkinData skin = Material;
		const float strength = clamp(a_actorWetness.x + a_actorWetness.y + skin.skinParams2.y, 0.0, 2.0);
		float droplets = 0.0;
		[branch] if (strength > 0.001)
			droplets = Skin::PerlinNoise(a_face ? a_uv : a_uv * skin.skinDetailParams.y, skin.wetParams.x, skin.wetParams.y, skin.wetParams.z, strength);
		return droplets * WetResponse();
	}

	// Lighting.hlsl:2202,2227-2236, in tangent space. Back faces store a negative z.
	float3 DropletNormal(float3 a_baseNormal, float3 a_detailedNormal, float a_droplets, float2 a_uv)
	{
		const SharedData::SkinData skin = Material;
		const float3 side = float3(1.0, 1.0, a_baseNormal.z < 0.0 ? -1.0 : 1.0);
		const float3 height = CalculateNormalFromHeight(a_droplets, skin.wetParams.w * 0.0005, a_uv);
		const float3 wetNormal = lerp(ReorientNormal(WetMap.xyz, height), a_baseNormal * side, saturate(skin.skinParams2.y - 1.0));
		return normalize(ReorientNormal(a_detailedNormal * side, wetNormal)) * side;
	}
}
#endif
