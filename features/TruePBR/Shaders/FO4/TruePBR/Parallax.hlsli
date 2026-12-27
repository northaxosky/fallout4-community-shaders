#ifndef FO4_TRUE_PBR_PARALLAX_HLSLI
#define FO4_TRUE_PBR_PARALLAX_HLSLI

#if defined(EMAT)
namespace TruePBRParallax
{
	// FO4: kernel compiles the coarse rule; this is upstream's TRUE_PBR mip.
	float MipLevel(float2 a_uv, Texture2D<float4> a_displacement)
	{
		float2 dims;
		a_displacement.GetDimensions(dims.x, dims.y);
		return max(ExtendedMaterials::GetMipLevelFromDims(a_uv, dims * 2.0) - 1.0, 0.0);
	}
}
#endif

#if defined(FO4_TRUE_PBR_PARALLAX)
#	include "FO4/TruePBR/RecordTextures.hlsli"
#endif

#if defined(FO4_TRUE_PBR_PARALLAX) && GRASS
#	include "GrassLighting/GrassLighting.hlsli"

namespace TruePBRParallax
{
	// RunGrass.hlsl:637-639; a_position is relative to the camera.
	float2 GrassOffset(float2 a_uv, float3 a_position, float a_displacementScale)
	{
		const float3 viewDirection = -normalize(a_position);
		const float3 faceNormal = PBR::GetThinSurfaceFaceNormal(a_position, viewDirection, float3(0, 0, 1));
		const float3 viewDirectionTS = mul(GrassLighting::CalculateTBN(faceNormal, -a_position, a_uv), viewDirection);
		const float heightOffset = SAMPLE_MATERIAL(g_tPbrDisplacement, g_sPbrDisplacement, a_uv).r - 0.5;
		return viewDirectionTS.xy * (0.02 * a_displacementScale * heightOffset / lerp(0.3, 1.0, saturate(viewDirectionTS.z)));
	}
}
#endif

#if defined(EMAT_OBJECT)
namespace TruePBRParallax
{
	// a_tbnTr's rows are the axes; only a model-space map stores its Z.
	float3 WorldNormal(float3 a_sample, float3x3 a_tbnTr)
	{
		float3 normal = a_sample * 2.0 - 1.0;
#	if !MODELSPACENORMALS
		normal.z = sqrt(1.0 - saturate(dot(normal.xy, normal.xy)));
#	endif
		return normalize(mul(normal, a_tbnTr));
	}

	struct Relief
	{
		float2 uv;
		float2 surfaceHeight;
		float mipLevel;
		DisplacementParams params;
		bool interlayer;
		bool coatNormalMap;
		float eta;
		float3 entryNormal;  // where the ray enters an interlayer coat
	};

	// Lighting.hlsl:1660-1690; a_params carries the warping fix.
	Relief Trace(TruePBRRecord::Row a_row, uint a_bound, float a_coatSample, float2 a_uv, float a_viewZ, float3 a_viewDirection, float3x3 a_tbnTr, float a_noise,
		Texture2D<float4> a_normalMap, SamplerState a_normalSampler, DisplacementParams a_params, bool a_applyMeshTV, StochasticOffsets a_meshOffset)
	{
		Relief relief = (Relief)0;
		relief.params = a_params;
		relief.params.HeightScale *= a_row.displacementScale;
#	if !BLEND
		relief.interlayer = (a_row.flags & TruePBRRecord::InterlayerParallax) != 0;
		[branch] if (relief.interlayer)
		{
			relief.params.DisplacementScale = 0.5;
			relief.params.DisplacementOffset = -0.25;
			relief.eta = TruePBRRecord::InterlayerEta(a_row.coatSpecularLevel, a_row.coatStrength * a_coatSample);
			relief.coatNormalMap = (a_row.flags & TruePBRRecord::CoatNormal) != 0 && (a_bound & PrepassLaneTexture::Features1) != 0;
			[branch] if (relief.coatNormalMap)
				relief.entryNormal = normalize(mul(SAMPLE_MATERIAL(g_tPbrFeatures1, g_sPbrFeatures1, a_uv).xyz * 2.0 - 1.0, a_tbnTr));
			else relief.entryNormal = WorldNormal(SAMPLE_MATERIAL(a_normalMap, a_normalSampler, a_uv).xyz, a_tbnTr);
			a_viewDirection = -refract(-a_viewDirection, relief.entryNormal, relief.eta);
		}
#	endif
		relief.mipLevel = MipLevel(a_uv, g_tPbrDisplacement);
		relief.uv = ExtendedMaterials::GetParallaxCoords(a_viewZ, a_uv, relief.mipLevel, a_viewDirection, a_tbnTr, a_noise, g_tPbrDisplacement, g_sPbrDisplacement, 0, ExtendedMaterials::HeightSourceMeshParallax, relief.params, a_applyMeshTV, a_meshOffset, relief.surfaceHeight);
		// Lighting.hlsl:1802-1804: puddles lie flat on the coat.
		if (relief.interlayer)
			relief.surfaceHeight.y = 0.0;
		return relief;
	}

	// Lighting.hlsl:1691-1693,3001,3013; a_normalSample is taken at a_relief.uv.
	float SunShadow(Relief a_relief, float3 a_normalSample, float a_viewZ, float3 a_lightDirection, float3x3 a_tbnTr, float a_noise, bool a_applyMeshTV, StochasticOffsets a_meshOffset)
	{
		const float shadowQuality = FO4Parallax::ShadowQuality(a_viewZ);
		[branch] if (!SharedData::extendedMaterialSettings.EnableShadows || shadowQuality <= 0.0) return 1.0;
#	if !BLEND
		[branch] if (a_relief.interlayer)
		{
#		if MODELSPACENORMALS
			// Lighting.hlsl:1978 swizzles here; the entry normal does not.
			a_normalSample = a_normalSample.xzy;
#		endif
			// Lighting.hlsl:2888-2891: light bends at the coat normal.
			const float3 coatNormal = a_relief.coatNormalMap ? a_relief.entryNormal : WorldNormal(a_normalSample, a_tbnTr);
			if (dot(a_lightDirection, coatNormal) > 0.0)
				a_lightDirection = -refract(-a_lightDirection, coatNormal, a_relief.eta);
		}
#	endif
		float sh0 = g_tPbrDisplacement.SampleLevel(g_sPbrDisplacement, a_relief.uv, a_relief.mipLevel).r;
#	if defined(TERRAIN_VARIATION_MESH)
		[branch] if (a_applyMeshTV)
			sh0 = StochasticHeightChannel(g_tPbrDisplacement, g_sPbrDisplacement, a_relief.uv, a_relief.mipLevel, 0, a_meshOffset);
#	endif
		return ExtendedMaterials::GetParallaxSoftShadowMultiplier(a_relief.uv, a_relief.mipLevel, mul(a_tbnTr, a_lightDirection), sh0, g_tPbrDisplacement, g_sPbrDisplacement, 0, ExtendedMaterials::HeightSourceMeshParallax, shadowQuality, a_noise, a_relief.params, a_applyMeshTV, a_meshOffset);
	}
}
#endif
#endif
