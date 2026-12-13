#ifndef FO4_TRUE_PBR_PREPASS_HLSLI
#define FO4_TRUE_PBR_PREPASS_HLSLI

#include "FO4/FO4ShaderData.hlsli"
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
	StructuredBuffer<TruePBRRecord::Row> Records : register(t68);

	struct Surface
	{
		float3 baseColor;  // after metal, as upstream material.BaseColor
		float3 f0;
		float roughness;
		float metallic;
		float ao;
	};

	// FO4: the vertex shader outputs pow(color, 2.2); invert it here.
	float3 EncodedVertexColor(float3 a_vertexColor)
	{
		return pow(a_vertexColor, 1.0 / 2.2);
	}

	// Base color and emission differ only in epsilon.
	float3 VertexColorWeight(float3 a_encoded, float a_epsilon)
	{
		float3 color = ColorManagement::PBRVertexColorToLinear(a_encoded);
		const float vertexAO = max(max(color.x, color.y), color.z);
		color = vertexAO == 0.0 ? float3(1.0, 1.0, 1.0) : color * lerp(1 / max(vertexAO, a_epsilon), 1, SharedData::truePBRSettings.VertexAOStrength);
		return Color::LinearSRGBToWorking(color);
	}

	// Lighting.hlsl:1533; landscape scales each layer before the blend.
	float4 ScaleRmaos(float4 a_rmaosSample, TruePBRRecord::Row a_row)
	{
		return a_rmaosSample * float4(a_row.roughnessScale, 1, 1, a_row.specularLevel);
	}

	// FO4: the landscape lane packs layer 2i into the low half of component i.
	uint LandscapeLayerId(uint2 a_lane, uint a_layer)
	{
		return (a_lane[a_layer >> 1] >> ((a_layer & 1) * 16)) & PrepassLandscapeLane::IdMask;
	}

	// LightingLandscape.hlsli:49-60; FO4: a vanilla layer's gloss is _s.g.
	float4 LandscapeLayerRmaos(float4 a_sample, TruePBRRecord::Row a_row)
	{
		return (a_row.flags & TruePBRRecord::Valid) != 0 ? ScaleRmaos(a_sample, a_row) : float4(1.0 - a_sample.g, 0.0, 1.0, 0.0);
	}

	// Lighting.hlsl:2043-2082; FO4: the sRGB view decodes the base color.
	Surface Decode(float3 a_baseSample, float4 a_rmaos, float3 a_encodedVertexColor)
	{
		Surface surface;
		surface.roughness = clamp(a_rmaos.x, PBR::Constants::MinRoughness, PBR::Constants::MaxRoughness);
		surface.metallic = saturate(a_rmaos.y);
		surface.ao = a_rmaos.z;
		const float3 base = Color::PBRMaterialToLinear(a_baseSample) * VertexColorWeight(a_encodedVertexColor, 0.001);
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

	// FO4: upstream's stochasticBlend (Lighting.hlsl:3414); class travels with gloss.
	Blended Blend(Surface a_surface, float a_coverage, float a_noise)
	{
		const float stochasticBlend = a_noise * a_noise < a_coverage ? 1.0 : 0.0;
		Blended blended;
		blended.albedo = float4(a_surface.baseColor, a_coverage);
		blended.normalAlpha = stochasticBlend;
		blended.gloss = float4(1.0 - a_surface.roughness, 0.0, 0.0, stochasticBlend);
		return blended;
	}

	// Lighting.hlsl:2823-2843; FO4: inverts pow(color * scale, 2.2).
	float3 Emission(float3 a_glow, float3 a_engineConstant, float a_scale, float3 a_encodedVertexColor)
	{
		if (a_scale <= 0.0)
			return 0.0;
		const float3 emitColor = ColorManagement::SRGBToWorking(pow(max(a_engineConstant, 0.0), 1.0 / 2.2) / a_scale) * a_scale;
		const float3 glowColor = ColorManagement::TextureToWorking(a_glow, true) * SharedData::linearLightingSettings.glowmapMult;
		return emitColor * Color::LinearToPBRMaterial(glowColor) * Color::LinearToPBRMaterial(VertexColorWeight(a_encodedVertexColor, 1e-4));
	}

	// Lighting.hlsl:2921 on the encoded vertex color, stored as 1 - vertexAO.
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

	// Lighting.hlsl:2948-2965; FO4: world wetness is upstream's wetness amount.
	float3 WetDarkening(float3 a_baseColor, float a_metallic, float a_wetness)
	{
		const float porosity = 1.0 - saturate(sqrt(a_metallic));
		return lerp(a_baseColor, pow(abs(a_baseColor), 1.0 + porosity * a_wetness * a_wetness), 0.5);
	}
}
#endif
