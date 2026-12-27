#ifndef FO4_TRUE_PBR_PREPASS_HLSLI
#define FO4_TRUE_PBR_PREPASS_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBuffer.hlsli"
#include "FO4/PrepassLane.h"
#include "FO4/TruePBR/Record.h"

// FO4: a composite includer has PBRMath in the TruePBR adapter's namespace.
#ifndef __PBR_MATH_HLSL__
// FO4: PBRMath reads this in thin-surface code the prepass never calls.
static const uint PBRFlags = 0;
#	include "Common/PBRMath.hlsli"
#endif

namespace TruePBRPrepass
{
	struct Surface
	{
		float3 baseColor;  // after metal, as upstream material.BaseColor
		float3 f0;
		float roughness;
		float metallic;
		float ao;
	};

	float3 VertexColorWeight(float3 a_encoded)
	{
		return Color::LinearSRGBToWorking(PBR::ApplyVertexAOStrength(ColorManagement::PBRVertexColorToLinear(a_encoded), SharedData::truePBRSettings.VertexAOStrength));
	}

	float GrassVertexAO(float3 a_encoded)
	{
		const float3 color = ColorManagement::PBRVertexColorToLinear(a_encoded);
		return max(max(color.x, color.y), color.z);
	}

	// RunGrass.hlsl:688-690: grass splits its vertex color into tint and AO.
	float3 GrassVertexTint(float3 a_encoded)
	{
		return Color::LinearSRGBToWorking(ColorManagement::PBRVertexColorToLinear(a_encoded) / max(GrassVertexAO(a_encoded), EPSILON_DIVISION));
	}

	// Lighting.hlsl:1922; landscape scales each layer before the blend.
	float4 ScaleRmaos(float4 a_rmaosSample, TruePBRRecord::Row a_row)
	{
		return a_rmaosSample * float4(a_row.roughnessScale, 1, 1, a_row.specularLevel);
	}

	// Lighting.hlsl:2502-2506.
	float BackFaceRoughnessScale(TruePBRRecord::Row a_row, bool a_frontFace)
	{
		return (a_row.flags & TruePBRRecord::ThinSurfaces) != 0 && !a_frontFace ? a_row.thinSurfaceBackRoughnessScale : 1.0;
	}

	// FO4: the landscape lane packs layer 2i into the low half of component i.
	uint LandscapeLayerLane(uint2 a_lane, uint a_layer)
	{
		return (a_lane[a_layer >> 1] >> ((a_layer & 1) * 16)) & 0xFFFF;
	}

	// LightingLandscape.hlsli:49-60; FO4: a vanilla layer's gloss is _s.g.
	float4 LandscapeLayerRmaos(float4 a_sample, TruePBRRecord::Row a_row)
	{
		return (a_row.flags & TruePBRRecord::Valid) != 0 ? ScaleRmaos(a_sample, a_row) : float4(1.0 - a_sample.g, 0.0, 1.0, 0.0);
	}

	// Lighting.hlsl:2501-2533; FO4: the sRGB view decodes the base color.
	Surface Decode(float3 a_baseSample, float4 a_rmaos, float3 a_vertexColor)
	{
		Surface surface;
		surface.roughness = clamp(a_rmaos.x, PBR::Constants::MinRoughness, PBR::Constants::MaxRoughness);
		surface.metallic = saturate(a_rmaos.y);
		surface.ao = a_rmaos.z;
		const float3 base = Color::PBRMaterialToLinear(a_baseSample) * a_vertexColor;
		surface.f0 = lerp(a_rmaos.www, base, surface.metallic.xxx);
		surface.baseColor = Color::LinearToPBRMaterial(base) * (1.0 - surface.metallic);
		return surface;
	}

	// Outputs a blended draw writes; F0 and AO blend by coverage beside them.
	struct Blended
	{
		float4 albedo;      // MRT0, by coverage
		float normalAlpha;  // MRT1 alpha
		float4 gloss;       // MRT3: gloss and the class
	};

	// Lighting.hlsl:4060; FO4: the lights read this, so its odds are linear.
	Blended Blend(Surface a_surface, float a_coverage, float a_noise)
	{
		const float stochasticBlend = a_noise < a_coverage ? 1.0 : 0.0;
		Blended blended;
		blended.albedo = float4(a_surface.baseColor, a_coverage);
		blended.normalAlpha = stochasticBlend;
		blended.gloss = float4(1.0 - a_surface.roughness, 0.0, 0.0, stochasticBlend);
		return blended;
	}

	// Lighting.hlsl:3433-3449; FO4: inverts pow(color * scale, 2.2).
	float3 Emission(float3 a_glow, float3 a_engineConstant, float a_scale, float3 a_encodedVertexColor)
	{
		if (a_scale <= 0.0)
			return 0.0;
		const float3 emitColor = ColorManagement::SRGBToWorking(pow(max(a_engineConstant, 0.0), 1.0 / 2.2) / a_scale) * a_scale;
		const float3 glowColor = ColorManagement::TextureToWorking(a_glow, true) * SharedData::linearLightingSettings.glowmapMult;
		return emitColor * Color::LinearToPBRMaterial(glowColor) * Color::LinearToPBRMaterial(VertexColorWeight(a_encodedVertexColor));
	}

	// Lighting.hlsl:3498-3511 on the encoded vertex color, stored as 1 - vertexAO.
	float VertexOcclusion(float3 a_encodedVertexColor)
	{
		const float vertexAO = ColorManagement::SRGBToWorking(max(max(a_encodedVertexColor.x, a_encodedVertexColor.y), a_encodedVertexColor.z));
		return 1.0 - lerp(1, vertexAO, SharedData::truePBRSettings.VertexAOStrength);
	}

	// Wet gloss relative to dry, so g = 0 keeps the authored roughness.
	float WetRoughness(float a_dryRoughness, float a_gloss, float a_dryGloss)
	{
		return a_dryGloss > 0.0 ? clamp(1.0 - (1.0 - a_dryRoughness) * a_gloss / a_dryGloss, PBR::Constants::MinRoughness, PBR::Constants::MaxRoughness) : a_dryRoughness;
	}

	// One lobe holds base and film; metal reflects through it and keeps its F0.
	void ApplyFilm(inout Surface a_surface, float a_coverage, float a_filmF0)
	{
		a_surface.roughness = max(a_surface.roughness * (1.0 - a_coverage), PBR::Constants::MinRoughness);
		a_surface.f0 = lerp(a_surface.f0, a_filmF0, a_coverage * (1.0 - a_surface.metallic));
	}

	// Lighting.hlsl:3526-3539.
	float Porosity(float a_metallic, uint a_flags)
	{
		return (a_flags & TruePBRRecord::TwoLayer) != 0 ? 0.0 : 1.0 - saturate(sqrt(a_metallic));
	}
}
#endif
