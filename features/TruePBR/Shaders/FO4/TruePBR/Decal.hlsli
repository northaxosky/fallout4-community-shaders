#ifndef FO4_TRUE_PBR_DECAL_HLSLI
#define FO4_TRUE_PBR_DECAL_HLSLI

#include "Common/Random.hlsli"
#include "FO4/TruePBR/Adapter.hlsli"
#include "FO4/TruePBR/Debug.hlsli"
#include "FO4/TruePBR/Record.h"

// FO4: the adapter put upstream's PBR namespace inside FO4TruePBR.
namespace FO4TruePBR
{
#include "FO4/TruePBR/Prepass.hlsli"
}

// FO4: b8 is bound only for projected decal groups; unbound reads zero.
cbuffer TruePBRDecalDraw : register(b8)
{
	uint4 DecalLane;  // x: the group's record id, 0 for a vanilla group
};

namespace TruePBRDecal
{
	// Rewrites a decal root's outputs; vanilla decals fade F0 and AO to neutral.
	void Shade(float2 a_pixel, float3 a_baseSample, float4 a_rmaosSample, float a_coverage, float a_wetness, float a_shade,
		inout float4 a_color, inout float4 a_normal, inout float4 a_material, inout float4 a_gloss, out float4 a_aux, out float4 a_f0)
	{
		a_aux = float4(1.0, 0.0, 1.0, a_coverage);
		a_f0 = float4(0.04, 0.04, 0.04, a_coverage);
		[branch] if (FO4SharedData::EnabledTruePBR == 0 || DecalLane.x == 0) return;
		const TruePBRRecord::Row row = FO4TruePBR::TruePBRPrepass::Records[DecalLane.x & 0xFFFF];
		if ((row.flags & TruePBRRecord::Valid) == 0)
			return;
		// Decals carry no vertex color and no gloss anchor, so roughness stays dry.
		FO4TruePBR::TruePBRPrepass::Surface surface = FO4TruePBR::TruePBRPrepass::Decode(a_baseSample, FO4TruePBR::TruePBRPrepass::ScaleRmaos(a_rmaosSample, row), 1.0);
		surface.baseColor = FO4TruePBR::TruePBRPrepass::WetDarkening(surface.baseColor, surface.metallic, a_wetness);
		const float noise = Random::InterleavedGradientNoise(a_pixel, SharedData::FrameCount);
		const FO4TruePBR::TruePBRPrepass::Blended blended = FO4TruePBR::TruePBRPrepass::Blend(surface, a_coverage, noise);
		a_color = float4(blended.albedo.xyz * a_shade, blended.albedo.w);
		a_normal.w = blended.normalAlpha;
		a_material = 0.0;
		a_gloss = blended.gloss;
		a_aux.z = surface.ao;
		a_f0.xyz = surface.f0;
		// The decal pass writes no emissive, so debug colors ride MRT0.
		float3 debugAlbedo = 0.0;
		float3 debugColor = a_color.xyz;
		[branch] if (TruePBRDebug::IsMaterialView())
		{
			TruePBRDebug::ApplyMaterial(surface.baseColor, surface.roughness, surface.f0, surface.ao, debugAlbedo, debugColor);
			a_color.xyz = debugColor;
		}
		else if (TruePBRDebug::IsRecordView())
		{
			TruePBRDebug::Apply(DecalLane.x, debugAlbedo, debugColor);
			a_color.xyz = debugColor;
		}
	}
}
#endif
