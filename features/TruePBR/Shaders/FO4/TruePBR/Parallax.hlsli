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
// FO4: the host binds this only for a record with displacement.
#	if defined(BSLIGHTING_PS_SOURCE)
Texture2D<float4> g_tPbrDisplacement : register(t82);
#		define g_sPbrDisplacement diffuseSampler
#	else
Texture2D<float4> g_tPbrDisplacement : register(t4);
SamplerState g_sPbrDisplacement : register(s4);
#	endif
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
	struct Result
	{
		float2 uv;
		float2 surfaceHeight;
		float mipLevel;
	};

	// Lighting.hlsl:1689-1690; a_params carries the warping fix.
	Result March(float2 a_uv, float a_viewZ, float3 a_viewDirection, float3x3 a_tbnTr, float a_noise, DisplacementParams a_params, bool a_applyMeshTV, StochasticOffsets a_meshOffset)
	{
		Result result;
		result.mipLevel = MipLevel(a_uv, g_tPbrDisplacement);
		result.uv = ExtendedMaterials::GetParallaxCoords(a_viewZ, a_uv, result.mipLevel, a_viewDirection, a_tbnTr, a_noise, g_tPbrDisplacement, g_sPbrDisplacement, 0, ExtendedMaterials::HeightSourceMeshParallax, a_params, a_applyMeshTV, a_meshOffset, result.surfaceHeight);
		return result;
	}

	// Lighting.hlsl:1691-1693,3001,3013.
	float SunShadow(Result a_march, float a_viewZ, float3 a_lightDirection, float3x3 a_tbnTr, float a_noise, DisplacementParams a_params, bool a_applyMeshTV, StochasticOffsets a_meshOffset)
	{
		const float shadowQuality = FO4Parallax::ShadowQuality(a_viewZ);
		[branch] if (!SharedData::extendedMaterialSettings.EnableShadows || shadowQuality <= 0.0) return 1.0;
		float sh0 = g_tPbrDisplacement.SampleLevel(g_sPbrDisplacement, a_march.uv, a_march.mipLevel).r;
#	if defined(TERRAIN_VARIATION_MESH)
		[branch] if (a_applyMeshTV)
			sh0 = StochasticHeightChannel(g_tPbrDisplacement, g_sPbrDisplacement, a_march.uv, a_march.mipLevel, 0, a_meshOffset);
#	endif
		return ExtendedMaterials::GetParallaxSoftShadowMultiplier(a_march.uv, a_march.mipLevel, mul(a_tbnTr, a_lightDirection), sh0, g_tPbrDisplacement, g_sPbrDisplacement, 0, ExtendedMaterials::HeightSourceMeshParallax, shadowQuality, a_noise, a_params, a_applyMeshTV, a_meshOffset);
	}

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
		float shadow;
		bool interlayer;
		float3 entryNormal;  // where the ray enters an interlayer coat
	};

	// Lighting.hlsl:1660-1694; a_params carries the warping fix.
	Relief Trace(TruePBRRecord::Row a_row, uint a_bound, float a_coatSample, float2 a_uv, float a_viewZ, float3 a_viewDirection, float3 a_lightDirection, float3x3 a_tbnTr, float a_noise,
		Texture2D<float4> a_normalMap, SamplerState a_normalSampler, DisplacementParams a_params, bool a_applyMeshTV, StochasticOffsets a_meshOffset)
	{
		Relief relief = (Relief)0;
		a_params.HeightScale *= a_row.displacementScale;
#	if !BLEND
		relief.interlayer = (a_row.flags & TruePBRRecord::InterlayerParallax) != 0;
		const bool coatNormalMap = (a_row.flags & TruePBRRecord::CoatNormal) != 0 && (a_bound & PrepassLaneTexture::Features1) != 0;
		float eta = 1.0;
		[branch] if (relief.interlayer)
		{
			a_params.DisplacementScale = 0.5;
			a_params.DisplacementOffset = -0.25;
			eta = TruePBRRecord::InterlayerEta(a_row.coatSpecularLevel, a_row.coatStrength * a_coatSample);
			[branch] if (coatNormalMap)
				relief.entryNormal = normalize(mul(SAMPLE_MATERIAL(g_tPbrFeatures1, g_sPbrFeatures1, a_uv).xyz * 2.0 - 1.0, a_tbnTr));
			else relief.entryNormal = WorldNormal(SAMPLE_MATERIAL(a_normalMap, a_normalSampler, a_uv).xyz, a_tbnTr);
			a_viewDirection = -refract(-a_viewDirection, relief.entryNormal, eta);
		}
#	endif
		const Result march = March(a_uv, a_viewZ, a_viewDirection, a_tbnTr, a_noise, a_params, a_applyMeshTV, a_meshOffset);
#	if !BLEND
		[branch] if (relief.interlayer)
		{
			// Lighting.hlsl:2888-2891: light bends at the coat normal.
			float3 coatNormal = relief.entryNormal;
			[branch] if (!coatNormalMap)
			{
				float4 marchedNormal;
#		if defined(TERRAIN_VARIATION_MESH)
				[branch] if (a_applyMeshTV)
					marchedNormal = StochasticEffectBias(a_normalMap, a_normalSampler, march.uv, a_meshOffset, SharedData::MipBias);
				else
#		endif
					marchedNormal = SAMPLE_MATERIAL(a_normalMap, a_normalSampler, march.uv);
#		if MODELSPACENORMALS
				// Lighting.hlsl:1978 swizzles here; the entry normal above does not.
				marchedNormal.xyz = marchedNormal.xzy;
#		endif
				coatNormal = WorldNormal(marchedNormal.xyz, a_tbnTr);
			}
			if (dot(a_lightDirection, coatNormal) > 0.0)
				a_lightDirection = -refract(-a_lightDirection, coatNormal, eta);
		}
#	endif
		relief.uv = march.uv;
		relief.surfaceHeight = march.surfaceHeight;
		relief.shadow = SunShadow(march, a_viewZ, a_lightDirection, a_tbnTr, a_noise, a_params, a_applyMeshTV, a_meshOffset);
		return relief;
	}
}
#endif
#endif
