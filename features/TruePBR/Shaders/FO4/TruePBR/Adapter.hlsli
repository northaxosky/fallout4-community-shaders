#ifndef FO4_TRUE_PBR_ADAPTER_HLSLI
#define FO4_TRUE_PBR_ADAPTER_HLSLI

#include "Common/BRDF.hlsli"
#include "Common/ColorManagement.hlsli"
#include "Common/LightDisk.hlsli"
#include "Common/Shading.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "FO4/TruePBR/Glint.hlsli"

// FO4: deferred stages shade mixed pixels; no object permutation applies.
#if defined(LANDSCAPE) || defined(TREE_ANIM) || defined(LODLANDSCAPE)
#	error "the TruePBR adapter is for the deferred stages, not a material pass"
#endif

// Private namespace keeps upstream's material types out of the global one.
#define TRUE_PBR
namespace FO4TruePBR
{
	// FO4: each pixel's own flags; Decode sets them from its record.
	static uint PBRFlags = 0;
	// FO4: without GLINT this skips upstream's sampler; ours replaces it.
#include "Common/LightingCommon.hlsli"
	namespace Glints
	{
		// FO4: PBR.hlsli's PrepareGlints names this; no FO4 stage calls it.
		void PrecomputeGlints(float a_noise, float2 a_uv, float2 a_dx, float2 a_dy, float a_screenSpaceScale, out GlintCachedVars a_vars)
		{
			a_vars = 0.0;
		}

		// FO4: the prepass chose the cell; its values travel in upstream's arguments.
		float4 SampleGlints2023NDF(float a_offsetX, float a_logDensity, float a_roughness, float a_offsetY, GlintCachedVars a_count, float3 a_H, float a_targetNDF, float a_maxNDF)
		{
			TruePBRGlint::Cell cell;
			cell.slopeOffset = float2(a_offsetX, a_offsetY);
			cell.roughness = a_roughness;
			cell.count = a_count;
			return TruePBRGlint::SampleNDF(cell, a_H, a_targetNDF, a_maxNDF);
		}
	}
#define GLINT
#include "Common/PBR.hlsli"
#undef GLINT
}
#undef TRUE_PBR
#endif
