#ifndef FO4_TRUE_PBR_DECAL_HLSLI
#define FO4_TRUE_PBR_DECAL_HLSLI

#include "Common/Random.hlsli"
#include "FO4/TruePBR/Adapter.hlsli"
#include "FO4/TruePBR/Debug.hlsli"
#include "FO4/TruePBR/Record.h"
#include "FO4/WetnessEffectsConsumer.hlsli"

// FO4: the adapter put upstream's PBR namespace inside FO4TruePBR.
namespace FO4TruePBR
{
#include "FO4/TruePBR/Prepass.hlsli"
}

// FO4: b8 is bound only for projected decal groups; unbound reads zero.
cbuffer TruePBRDecalDraw : register(b8)
{
	uint4 DecalLane;  // x: the group's record id, 0 for a vanilla group; y: emissive bound
};

// FO4: stock decal roots leave t10 free; the host binds a PBR group's emissive.
Texture2D<float4> g_tDecalEmissive : register(t10);
SamplerState g_sDecalEmissive : register(s10);

namespace TruePBRDecal
{
	bool IsRecordGroup()
	{
		// HLSL && evaluates both sides, so the branch skips the load.
		[branch] if (FO4SharedData::EnabledTruePBR == 0 || DecalLane.x == 0) return false;
		return (TruePBRRecord::Records[DecalLane.x & 0xFFFF].flags & TruePBRRecord::Valid) != 0;
	}

	// Rewrites a decal root's outputs; vanilla decals fade F0 and AO to neutral.
	void Shade(float2 a_pixel, float2 a_uv, float a_lod, float3 a_baseSample, float4 a_rmaosSample, float a_coverage, float a_soaked, float a_shade,
		float3 a_viewPosition, float3 a_shadingNormal, float3 a_receiverNormal,
		inout float4 a_color, inout float4 a_normal, inout float4 a_material, inout float4 a_gloss, inout float4 a_emissive, out float4 a_aux, out float4 a_f0)
	{
		a_aux = float4(1.0, 0.0, 1.0, a_coverage);
		a_f0 = float4(0.04, 0.04, 0.04, a_coverage);
		[branch] if (!IsRecordGroup()) return;
		const TruePBRRecord::Row row = TruePBRRecord::Records[DecalLane.x & 0xFFFF];
		// Decals carry no vertex color and no anchor for native wet gloss.
		FO4TruePBR::TruePBRPrepass::Surface surface = FO4TruePBR::TruePBRPrepass::Decode(a_baseSample, FO4TruePBR::TruePBRPrepass::ScaleRmaos(a_rmaosSample, row), 1.0);
#ifdef WETNESS_EFFECTS
		const FO4Wetness::Surface wet = FO4Wetness::ResolveProjectedFilm(a_viewPosition, a_shadingNormal, a_receiverNormal);
		a_soaked = max(a_soaked, wet.darkening);
		FO4TruePBR::TruePBRPrepass::ApplyFilm(surface, FO4Wetness::FilmCoverage(wet, surface.roughness, surface.f0, surface.metallic), FO4Wetness::FilmF0);
#endif
		surface.baseColor = FO4Wetness::WetAlbedo(surface.baseColor, a_soaked, FO4TruePBR::TruePBRPrepass::Porosity(surface.metallic, row.flags));
		const float noise = Random::InterleavedGradientNoise(a_pixel, SharedData::FrameCount);
		const FO4TruePBR::TruePBRPrepass::Blended blended = FO4TruePBR::TruePBRPrepass::Blend(surface, a_coverage, noise);
		a_color = float4(blended.albedo.xyz * a_shade, blended.albedo.w);
		a_normal.w = blended.normalAlpha;
		a_material = 0.0;
		a_gloss = blended.gloss;
		a_aux.z = surface.ao;
		a_f0.xyz = surface.f0;
		a_emissive = float4(0.0, 0.0, 0.0, a_coverage);
		// Upstream decals emit white at scale 1 (TruePBR.cpp:1837-1877).
		[branch] if (DecalLane.y != 0)
			a_emissive.xyz = FO4TruePBR::TruePBRPrepass::Emission(g_tDecalEmissive.SampleLevel(g_sDecalEmissive, a_uv, a_lod).xyz, 1.0, 1.0, 1.0);
		[branch] if (TruePBRDebug::IsMaterialView())
			TruePBRDebug::ApplyMaterial(surface.baseColor, surface.roughness, surface.f0, surface.ao, a_color.xyz, a_emissive.xyz);
		else if (TruePBRDebug::IsRecordView())
			TruePBRDebug::Apply(DecalLane.x, a_color.xyz, a_emissive.xyz);
	}
}
#endif
