// FO4: variants that can shade a record; the rest keep the vanilla path.
#if defined(FO4_TRUE_PBR)
#	if TEXTURE && !LANDSCAPE && !INSTANCED && !TESSELLATE_DISP_HEIGHT && !(HAIR || EYE || FACE || SKIN_TINT || LOD_LANDSCAPE || PIPBOY_SCREEN || MENU_SCREEN || DISMEMBERMENT_MEATCUFF || BONE_TINTING)
#		define FO4_TRUE_PBR_OBJECT_VARIANT
#	elif LANDSCAPE && !INSTANCED && !COMBINED
#		define FO4_TRUE_PBR_LANDSCAPE_VARIANT
#	endif
// The host sets FO4_TRUE_PBR_DRAW only while it draws a record.
#	if defined(FO4_TRUE_PBR_DRAW) && defined(FO4_TRUE_PBR_OBJECT_VARIANT)
#		define FO4_TRUE_PBR_BRANCH
#	elif defined(FO4_TRUE_PBR_DRAW) && defined(FO4_TRUE_PBR_LANDSCAPE_VARIANT)
#		define FO4_TRUE_PBR_LANDSCAPE
#	endif
// FO4: stock interpolates decoded vertex color; upstream decodes per pixel.
#	if VC && (defined(FO4_TRUE_PBR_OBJECT_VARIANT) || defined(FO4_TRUE_PBR_LANDSCAPE_VARIANT))
#		define FO4_ENCODED_VERTEX_COLOR
#	endif
#endif

#if defined(BSDFPREPASS_PS_SOURCE)
// SPDX-License-Identifier: GPL-3.0-or-later WITH FO4-CS-Modding-Exception
// Exact AE 1.11.240 PrePass admitted pixel-stage permutations.

#	ifndef ALPHA_TEST
#		define ALPHA_TEST 0
#	endif

#	ifndef MODELSPACENORMALS
#		define MODELSPACENORMALS 0
#	endif

#	ifndef EARLYDEPTH
#		define EARLYDEPTH 0
#	endif

#	ifndef BLEND
#		define BLEND 0
#	endif

#	ifndef SKEW_SPECULAR_ALPHA
#		define SKEW_SPECULAR_ALPHA 0
#	endif

#	ifndef VC
#		define VC 0
#	endif

#	ifndef GLOWMAP
#		define GLOWMAP 0
#	endif

#	ifndef GRADIENT_REMAP
#		define GRADIENT_REMAP 0
#	endif

#	ifndef ADDITIONAL_ALPHA_MASK
#		define ADDITIONAL_ALPHA_MASK 0
#	endif

#	ifndef SKIN_TINT
#		define SKIN_TINT 0
#	endif

#	ifndef BONE_TINTING
#		define BONE_TINTING 0
#	endif

#	ifndef HAIR
#		define HAIR 0
#	endif

#	ifndef EYE
#		define EYE 0
#	endif

#	ifndef FACE
#		define FACE 0
#	endif

#	ifndef TESSELLATE_DISP_HEIGHT
#		define TESSELLATE_DISP_HEIGHT 0
#	endif

#	ifndef LOD_LANDSCAPE
#		define LOD_LANDSCAPE 0
#	endif

#	ifndef MENU_SCREEN
#		define MENU_SCREEN 0
#	endif

#	ifndef INSTANCED
#		define INSTANCED 0
#	endif

#	ifndef TEXTURE
#		define TEXTURE 1
#	endif

#	ifndef TREE_ANIM
#		define TREE_ANIM 0
#	endif

#	ifndef PIPBOY_SCREEN
#		define PIPBOY_SCREEN 0
#	endif

#	ifndef LANDSCAPE
#		define LANDSCAPE 0
#	endif

#	ifndef LAND_LOD_BLEND
#		define LAND_LOD_BLEND 0
#	endif

#	ifndef COMBINED
#		define COMBINED 0
#	endif

#	ifndef DISMEMBERMENT
#		define DISMEMBERMENT 0
#	endif

#	ifndef DISMEMBERMENT_MEATCUFF
#		define DISMEMBERMENT_MEATCUFF 0
#	endif

// Blended draws keep the class beneath, so only opaque skin takes the model.
#	if defined(CS_SKIN) && (FACE || SKIN_TINT) && !BLEND && !DISMEMBERMENT_MEATCUFF
#		define FO4_SKIN
#		if FACE
#			define FO4_SKIN_FACE true
#		else
#			define FO4_SKIN_FACE false
#		endif
#	endif

// FO4: upstream's mesh exclusions; LOD terrain is LODLANDSCAPE.
#	if defined(WETNESS_EFFECTS) && (!EYE || defined(FO4_SKIN)) && !TREE_ANIM && !(LOD_LANDSCAPE && !BONE_TINTING) && !PIPBOY_SCREEN && !MENU_SCREEN
#		define FO4_WETNESS
// FO4: meat-cuff pixel cells may omit the skinned bit their vertex cell has.
#		if SKINNED || DISMEMBERMENT_MEATCUFF
#			define FO4_WETNESS_SKINNED 1
#		else
#			define FO4_WETNESS_SKINNED 0
#		endif
#		if FO4_WETNESS_SKINNED || GRASS
#			define FO4_WETNESS_PUDDLES false
#		else
#			define FO4_WETNESS_PUDDLES true
#		endif
// FO4: hull and domain stay native, so tessellated skins lack a bind pose.
#		if GRASS || (FO4_WETNESS_SKINNED && TESSELLATE_DISP_HEIGHT)
#			define FO4_WETNESS_RAIN_FLOW false
#		else
#			define FO4_WETNESS_RAIN_FLOW true
#		endif
#		if SKIN_TINT || FACE || HAIR
#			define FO4_WETNESS_SKIN true
#		else
#			define FO4_WETNESS_SKIN false
#		endif
#		if BLEND && !(HAIR || EYE || SKIN_TINT || INSTANCED || LANDSCAPE || DISMEMBERMENT_MEATCUFF)
#			define FO4_WETNESS_DECAL
#		endif
#	endif
// Sweat and water of the owning actor; its clothes and hair take them too.
#	if defined(CS_SKIN) && defined(FO4_WETNESS)
#		if FO4_WETNESS_SKINNED && !LANDSCAPE
#			define FO4_ACTOR_WETNESS
#		endif
#		if !defined(FO4_SKIN) && (defined(FO4_ACTOR_WETNESS) || HAIR)
#			define FO4_MESH_WETNESS
#		endif
#	endif
// FO4: every pair carries the lane, since the PS may omit the skinned bit.
#	if defined(WETNESS_EFFECTS) && !TESSELLATE_DISP_HEIGHT
#		define FO4_WETNESS_MODEL_POSITION
#	endif

// MRT4 alpha carries 1 - vertexAO for SSGI and Skylighting (upstream Masks2.x).
#	if defined(SSGI) || defined(SKYLIGHTING)
#		define FO4_PREPASS_VERTEX_AO 1
#	endif

// FO4: R parallax shadow, G skin or contact, B AO, A clump, lean or PBR.
#	if defined(EXTENDED_MATERIALS) || defined(SUBSURFACE_SCATTERING) || defined(FO4_TRUE_PBR) || defined(CS_SKIN) || defined(GRASS_LIGHTING) || defined(TERRAIN_BLENDING)
#		define FO4_PREPASS_AUX
#	endif

// FO4: shared target; F0 or skin masks in RGB, the record id in alpha.
#	if defined(FO4_TRUE_PBR) || defined(CS_SKIN)
#		define FO4_PREPASS_RECORD
#	endif

// FO4: loaded landscape replays over the objects that stand in it.
#	if defined(TERRAIN_BLENDING) && LANDSCAPE && !BLEND && !INSTANCED
#		define FO4_TERRAIN_BLENDING
#	endif

#	if defined(OG)
// OG blends have no motion target or tessellated frame-position inputs.
#		define PREPASS_MOTION_VECTOR (!BLEND)
#	else
#		define PREPASS_MOTION_VECTOR (!BLEND || TESSELLATE_DISP_HEIGHT || DISMEMBERMENT_MEATCUFF)
#	endif

// FO4: PARALLAX/LANDSCAPE map to prepass variants that carry world position.
#	if defined(EXTENDED_MATERIALS) && !TESSELLATE_DISP_HEIGHT && !(defined(OG) && BLEND)
// Lighting.hlsl:1659: a model-space mesh marches only when skinned.
#		if TEXTURE && !LANDSCAPE && !(MODELSPACENORMALS && !(SKINNED && defined(FO4_TRUE_PBR_BRANCH))) && !(LOD_LANDSCAPE || SKIN_TINT || HAIR || EYE || FACE || (TREE_ANIM && !defined(FO4_TRUE_PBR_BRANCH)) || GRASS || DISMEMBERMENT_MEATCUFF || PIPBOY_SCREEN || MENU_SCREEN)
#			define EMAT
#			define EMAT_OBJECT
#		elif LANDSCAPE && !INSTANCED
#			define EMAT
#			define EMAT_LANDSCAPE
#		endif
#	endif

// Lighting.hlsl marches; grass takes RunGrass's single tap.
#	if defined(FO4_TRUE_PBR_BRANCH) && (defined(EMAT_OBJECT) || (GRASS && defined(EXTENDED_MATERIALS) && !(defined(OG) && BLEND)))
#		define FO4_TRUE_PBR_PARALLAX
#	endif

// A PBR pixel rewrites every output, so it skips the vanilla film.
#	if defined(FO4_TRUE_PBR_BRANCH) || defined(FO4_TRUE_PBR_LANDSCAPE)
#		define FO4_VANILLA_FILM [branch] if (!pbrPixel)
// Skin stores its film for the light passes.
#	elif defined(FO4_SKIN)
#		define FO4_VANILLA_FILM [branch] if (!FO4Skin::Enabled())
#	else
#		define FO4_VANILLA_FILM
#	endif

// FO4: OG blends carry no world position; instanced terrain is never drawn.
#	if defined(SHADER_FIXES) && LANDSCAPE && !INSTANCED && !(defined(OG) && BLEND)
#		define FO4_LANDSCAPE_SEAMS
#	endif

#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/ShaderFixes.hlsli"
#	if LANDSCAPE
#		include "FO4/LandscapeSeams.hlsli"
#	endif
#	include "FO4/HairSpecularConsumer.hlsli"
#	if defined(FO4_SKIN) || defined(FO4_MESH_WETNESS)
#		include "FO4/Skin/Prepass.hlsli"
#	endif
#	include "FO4/PrepassLane.h"
#	if defined(FO4_TRUE_PBR)
#		include "FO4/TruePBR/Debug.hlsli"
#		if defined(FO4_TRUE_PBR_BRANCH)
#			include "FO4/TruePBR/Prepass.hlsli"
#			if BLEND
#				include "Common/Random.hlsli"
#			else
#				include "FO4/TruePBR/Features.hlsli"
#			endif
#			if GRASS
#				include "FO4/TruePBR/Parallax.hlsli"
#			endif
#		elif defined(FO4_TRUE_PBR_LANDSCAPE)
#			include "FO4/TruePBR/Prepass.hlsli"
#			include "FO4/TruePBR/FeatureBytes.hlsli"
#			include "FO4/TruePBR/Glint.hlsli"
#		endif
#	endif
#	if defined(GRASS_LIGHTING) && GRASS
#		include "Common/Random.hlsli"
#		include "FO4/GrassLightingConsumer.hlsli"
#		include "GrassLighting/GrassLighting.hlsli"
#	endif
#	include "FO4/WetnessEffectsConsumer.hlsli"
#	if defined(VANILLA_PBR)
#		include "Common/Random.hlsli"
#	endif

// The Effects11 prepass contribution also owns the puddle bit. FO4 has
// linear albedo here. Apply Skyrim's Lambert exponent once, before lighting,
// without changing alpha, gradient coordinates, emissive or the interface.
float3 PresetAlbedo(float3 color)
{
#	if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_WET) && !PIPBOY_SCREEN && !MENU_SCREEN
	float power = SharedData::enbSettings.ColorPow;
	[branch] if (SharedData::enbSettings.Enable && power != 1.0) return pow(abs(color), power);
#	endif
	return color;
}

// FO4: Skyrim mesh exclusions as prepass variants; host rejects object LOD.
#	if defined(TERRAIN_VARIATION) && TEXTURE && !LANDSCAPE && !(LOD_LANDSCAPE || SKIN_TINT || HAIR || EYE || TREE_ANIM || GRASS || DISMEMBERMENT_MEATCUFF)
#		define TERRAIN_VARIATION_MESH
#	endif

// FO4: the engine never draws instanced terrain, so it stays stock.
#	if defined(TERRAIN_VARIATION) && ((LANDSCAPE && !INSTANCED) || defined(TERRAIN_VARIATION_MESH))
#		include "Common/Random.hlsli"
#		include "TerrainVariation/TerrainVariation.hlsli"
#	endif

#	if defined(TERRAIN_BLENDING)
#		include "TerrainBlending/GroundContact.hlsli"
#	endif
#	if defined(FO4_TERRAIN_BLENDING)
#		include "FO4/TerrainBlending/Contact.hlsli"
// FO4: b8 is bound only during the contact replay; unbound reads zero.
cbuffer TerrainBlendingDraw : register(b8)
{
	uint TerrainBlendingPass;  // 0 the land itself, 1 colour lerp, 2 data replace
	uint3 TerrainBlendingPad;
};
#	endif

#	if defined(TERRAIN_VARIATION) && LANDSCAPE && !INSTANCED
// FO4: live master toggle; off keeps the stock sample.
float4 SampleTerrainVariation(Texture2D tex, SamplerState samp, float2 uv, StochasticOffsets offsets)
{
	float4 result;
	[branch] if (FO4SharedData::EnabledTerrainVariation != 0)
		result = StochasticEffectBias(tex, samp, uv, offsets, SharedData::MipBias);
	else result = SAMPLE_MATERIAL(tex, samp, uv);
	return result;
}
#	endif

#	if defined(FO4_TERRAIN_BLENDING)
// A contact pixel's UV jumps at object edges, so it brings its own gradients.
float4 SampleContactTerrain(Texture2D tex, SamplerState samp, float2 uv
#		if defined(TERRAIN_VARIATION)
	,
	StochasticOffsets offsets
#		endif
)
{
	[branch] if (TerrainBlendingPass != 0)
	{
#		if defined(TERRAIN_VARIATION)
		[branch] if (FO4SharedData::EnabledTerrainVariation != 0) return StochasticBlendColorTaps(
			tex.SampleGrad(samp, uv + offsets.offset1, GroundContact::UvDx, GroundContact::UvDy),
			tex.SampleGrad(samp, uv + offsets.offset2, GroundContact::UvDx, GroundContact::UvDy), offsets);
#		endif
		return tex.SampleGrad(samp, uv, GroundContact::UvDx, GroundContact::UvDy);
	}
#		if defined(TERRAIN_VARIATION)
	return SampleTerrainVariation(tex, samp, uv, offsets);
#		else
	return SAMPLE_MATERIAL(tex, samp, uv);
#		endif
}
#	endif

cbuffer PerFrame_CB12 : register(b12)
{
	row_major float4x4 WorldToView;
	row_major float4x4 ViewToClip;
	row_major float4x4 WorldToClip;
	row_major float4x4 ViewToWorld;
	row_major float4x4 ClipToWorld;
	row_major float4x4 ClipToView;
	row_major float4x4 FirstPersonClipToView;
	float4 HairSpecularScaleAndPower;
	float4 HairSpecularShift;
	float4 WorldWetnessAndRainTransition;

	float4 PreviousWorldToClip_row0;
	float4 PreviousWorldToClip_row1;
	float4 PreviousWorldToClip_row2;
	float4 PreviousWorldToClip_row3;

	float4 PosAdjust;
	float4 PreviousPosAdjust;

	float4 UnjitteredWorldToClip_row0;
	float4 UnjitteredWorldToClip_row1;
	float4 UnjitteredWorldToClip_row2;
	float4 UnjitteredWorldToClip_row3;
};

#	if INSTANCED && !LANDSCAPE
struct InstanceRecord
{
	float4 rows[9];
};

cbuffer PerInstance_CB13 : register(b13)
{
	InstanceRecord cb13_instances[455];
};
#	endif

#	if PIPBOY_SCREEN
cbuffer PerPipboy_CB0 : register(b0)
{
	float4 PipboyParams;
};
#	elif LOD_LANDSCAPE && !BONE_TINTING
cbuffer PerLod_CB0 : register(b0)
{
	float4 LandLODParamsPS;  // LOD noise offset.
};
#	elif LANDSCAPE && LAND_LOD_BLEND
cbuffer PerLandLod_CB0 : register(b0)
{
	float4 LandLODParamsPS;
};
#	endif

cbuffer PerCall_CB2 : register(b2)
{
	float4 SpecularParam;       // Scroll anchor and alpha.
	float4 EmissiveColor_row0;  // Specular tint.
#	if BLEND
	float4 AlphaScale_row0;  // Blend parameters.
#	endif
#	if SKIN_TINT
	float4 TintColor;
#	endif
#	if GRADIENT_REMAP
	float4 TintColor_row0;  // Gradient-remap parameters.
#	elif HAIR
#		if BLEND
	float4 AlphaScale_row1;  // Hair parameters.
#		else
	float4 EmissiveColor_row1;  // Hair parameters.
#		endif
#	endif
#	if COMBINED
	float4 AlphaScale_row1;  // Scroll delta.
#		define SpecularParam2_row0 AlphaScale_row1
#	elif HAIR && GRADIENT_REMAP && !BLEND
	float4 TintColor_row1;  // Scroll delta.
#		define SpecularParam2_row0 TintColor_row1
#	elif HAIR && !BLEND
	float4 EmissiveColor_row2;  // Scroll delta.
#		define SpecularParam2_row0 EmissiveColor_row2
#	else
	float4 SpecularParam2_row0;  // Scroll delta.
#	endif
#	if LANDSCAPE
	float4 WetnessControl_Reflect;  // Landscape material gate.
#	else
	// The host finds this lane by its slot before WetnessControl_Spec.
	uint4 PrepassFeatureLane;
#	endif
#	if LANDSCAPE
	float4 WetnessControl_Spec;   // Landscape flags.
	float4 WetnessControl_Spec1;  // Landscape flags.
	float4 WetnessControl_Spec2;  // Landscape flags.
	float4 WetnessControl_Spec3;  // Landscape flags.
#	else
	float4 WetnessControl_Spec;  // Material flags.
#	endif
#	if EYE && DISMEMBERMENT
	float4 cb2_cut_tangent;
	float4 WetnessControl_Spec2;       // Cut-plane bitangent.
	float4 WetnessControl_Spec3_row0;  // Cut-plane normal.
	float4 WetnessControl_Spec3_row1;
#	elif EYE && DISMEMBERMENT_MEATCUFF
	float4 cb2_cut_tangent;
	float4 cb2_cut_bitangent;
#	endif
#	if ADDITIONAL_ALPHA_MASK
	float4 cb2_alpha_mask_params;
#	endif
#	if BONE_TINTING
	float4 cb2_bone_tint_params;
#	endif
	float4 cb2_material_id_and_smoothness;
};

#	if EYE && COMBINED
// Combined eye draws take per-instance surface state from t4/t6, not PerCall_CB2.
struct EyeInstance
{
	float4 scroll;
	float3 specularTint;
	float4 alphaRefAndFlags;
	float fadeFlag;
	float4 pad_12_15;
	uint3 textureSlices;
	uint pad_19;
	uint gradientSlice;
	float gradientV;
	float smoothness;
};

struct EyeMaterialRecord
{
	float4 pad_0_23[6];
	float materialIndex;
};

StructuredBuffer<EyeInstance> g_bEyeInstances : register(t4);
StructuredBuffer<EyeMaterialRecord> g_bEyeMaterials : register(t6);

Texture2DArray<float4> g_tEyeAlbedo : register(t0);
Texture2DArray<float4> g_tEyeNormalMap : register(t1);
Texture2DArray<float4> g_tEyeMaterial : register(t2);

SamplerState g_sAlbedo : register(s0);
SamplerState g_sNormalMap : register(s1);
SamplerState g_sMaterial : register(s2);
#	elif TEXTURE && !LANDSCAPE
Texture2D<float4> g_tAlbedo : register(t0);
Texture2D<float4> g_tNormalMap : register(t1);
#		if HAIR && !BLEND
Texture2D<float4> g_tHairMaterial : register(t3);
#		else
Texture2D<float4> g_tMaterial : register(t2);
#		endif

SamplerState g_sAlbedo : register(s0);
SamplerState g_sNormalMap : register(s1);
#		if HAIR && !BLEND
SamplerState g_sHairMaterial : register(s3);
#		else
SamplerState g_sMaterial : register(s2);
#		endif
#	endif
#	if GLOWMAP && (!HAIR || BLEND)
Texture2D<float4> g_tGlowMap : register(t3);
SamplerState g_sGlowMap : register(s3);
#	elif defined(FO4_TRUE_PBR_BRANCH)
// FO4: skinned decals have no glow map class; the prepass lane binds this.
Texture2D<float4> g_tPbrEmissive : register(t7);
SamplerState g_sPbrEmissive : register(s7);
#	endif
#	if GRADIENT_REMAP && EYE && COMBINED
Texture2DArray<float4> g_tEyeGradient : register(t5);
SamplerState g_sGradient : register(s5);
#	elif GRADIENT_REMAP
Texture2D<float4> g_tGradient : register(t5);
SamplerState g_sGradient : register(s5);
#	endif
#	if ADDITIONAL_ALPHA_MASK
Texture2D<float4> g_tAlphaMask : register(t12);
SamplerState g_sAlphaMask : register(s12);
Texture2D<float4> g_tDitherMask : register(t15);
#	endif
#	if BONE_TINTING
Texture2D<float4> g_tBoneIndex : register(t13);
SamplerState g_sBoneIndex : register(s13);
Texture2D<float4> g_tBoneTint : register(t14);
SamplerState g_sBoneTint : register(s14);
#	endif
#	if FACE
Texture2D<float4> g_tFaceDetail : register(t8);
SamplerState g_sFaceDetail : register(s8);
#	endif
#	if EYE && (DISMEMBERMENT || DISMEMBERMENT_MEATCUFF)
Texture2D<float4> g_tCutAlbedo : register(t9);
SamplerState g_sCutAlbedo : register(s9);
Texture2D<float4> g_tCutNormalMap : register(t10);
SamplerState g_sCutNormalMap : register(s10);
Texture2D<float4> g_tCutMaterial : register(t11);
SamplerState g_sCutMaterial : register(s11);
#	endif
#	if PIPBOY_SCREEN
Texture2D<float4> g_tPipboyScreen : register(t4);
SamplerState g_sPipboyScreen : register(s4);
#	elif MENU_SCREEN
Texture2D<float4> g_tMenuOverlay : register(t4);
SamplerState g_sMenuOverlay : register(s4);
#	endif
#	if LOD_LANDSCAPE && !BONE_TINTING
Texture2D<float4> g_tLodColorNoise : register(t13);
SamplerState g_sLodColorNoise : register(s13);
Texture2D<float4> g_tLodNormalNoise : register(t15);
SamplerState g_sLodNormalNoise : register(s15);
#	endif

#	if LANDSCAPE && INSTANCED
struct LandInstanceRecord
{
	float4 pad_0_3;
	float2 pad_4_5;
	int lodSlice;
	int layerSlices[12];
};

StructuredBuffer<LandInstanceRecord> g_bLandInstances : register(t4);

Texture2DArray<float4> g_tLandAlbedo : register(t0);
Texture2DArray<float4> g_tLandNormal : register(t1);
Texture2DArray<float4> g_tLandMaterial : register(t2);
SamplerState g_sLandAlbedo : register(s0);
SamplerState g_sLandNormal : register(s1);
SamplerState g_sLandMaterial : register(s2);
#	elif LANDSCAPE
Texture2D<float4> g_tLandAlbedo[4] : register(t0);
Texture2D<float4> g_tLandNormal[4] : register(t4);
Texture2D<float4> g_tLandMaterial[4] : register(t8);
SamplerState g_sLandAlbedo[4] : register(s0);
SamplerState g_sLandNormal[4] : register(s4);
SamplerState g_sLandMaterial[4] : register(s8);
#	endif

#	if LANDSCAPE && LAND_LOD_BLEND && INSTANCED
Texture2DArray<float4> g_tLandLodAlbedo : register(t3);
SamplerState g_sLandLodAlbedo : register(s3);
#	elif LANDSCAPE && LAND_LOD_BLEND
Texture2D<float4> g_tLandLodAlbedo : register(t14);
SamplerState g_sLandLodAlbedo : register(s14);
#	endif

#	if LANDSCAPE && LAND_LOD_BLEND
Texture2D<float4> g_tLandColorNoise : register(t13);
SamplerState g_sLandColorNoise : register(s13);
Texture2D<float4> g_tLandNormalNoise : register(t15);
SamplerState g_sLandNormalNoise : register(s15);
#	endif

#	if defined(EMAT)
#		include "Common/Random.hlsli"

// FO4: landscape spans 2x Skyrim's units per UV (uv/48 vs /96), so halve depth.
static const float FO4DepthScale = 0.5;

// FO4: no height marker; need a mipped _s whose alpha doesn't average 1.
float HeightScaleOf(Texture2D<float4> a_texture, SamplerState a_sampler)
{
	uint width, height, mips;
	a_texture.GetDimensions(0, width, height, mips);
	if ((max(width, height) >> (mips - 1)) > 4)
		return 0.0;
	return a_texture.SampleLevel(a_sampler, 0.5, mips - 1).a < 254.5 / 255.0 ? FO4DepthScale : 0.0;
}
// FO4: the host binds the draw's slice alone at t24.
namespace Permutation
{
	static const uint4 HeightPyramidSlices = 0;
}
#	endif
#	if defined(EMAT_OBJECT)
// FO4: LANDSCAPE is always defined as 0/1; the kernel tests defined().
#		undef LANDSCAPE
#		include "ExtendedMaterials/ExtendedMaterials.hlsli"
#		define LANDSCAPE 0
#		include "FO4/ObjectParallax.hlsli"
#		if defined(FO4_TRUE_PBR_BRANCH)
#			include "FO4/TruePBR/Parallax.hlsli"
#		endif
#	elif defined(EMAT_LANDSCAPE)
// FO4: four layers, height in each _s alpha; layers 5-6 weigh zero.
struct EMLandscapeInput
{
	float4 LandBlendWeights1;
	float4 LandBlendWeights2;
	float4 WorldPosition;
};
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
// FO4: the prepass lane binds each PBR layer's displacement here.
Texture2D<float4> g_tLandDisplacement[4] : register(t78);
#			define FO4_LAND_DISPLACEMENT g_tLandDisplacement
#		else
#			define FO4_LAND_DISPLACEMENT g_tLandMaterial
#		endif
// FO4: no Terrain Helper; main sets the bits of PBR displacement layers.
namespace Permutation
{
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
	static uint ExtraFeatureDescriptor = 0;
#		else
	static const uint ExtraFeatureDescriptor = 0;
#		endif
	namespace ExtraFeatureFlags
	{
		static const int THLand0HasDisplacement = (1 << 0);
		static const int THLand1HasDisplacement = (1 << 1);
		static const int THLand2HasDisplacement = (1 << 2);
		static const int THLand3HasDisplacement = (1 << 3);
		static const int THLand4HasDisplacement = (1 << 4);
		static const int THLand5HasDisplacement = (1 << 5);
		static const int THLandHasDisplacement = (1 << 9);
	}
}
#		define PS_INPUT EMLandscapeInput
#		define TexColorSampler g_tLandMaterial[0]
#		define TexLandColor2Sampler g_tLandMaterial[1]
#		define TexLandColor3Sampler g_tLandMaterial[2]
#		define TexLandColor4Sampler g_tLandMaterial[3]
#		define TexLandColor5Sampler g_tLandMaterial[3]
#		define TexLandColor6Sampler g_tLandMaterial[3]
#		define TexLandTHDisp0Sampler FO4_LAND_DISPLACEMENT[0]
#		define TexLandTHDisp1Sampler FO4_LAND_DISPLACEMENT[1]
#		define TexLandTHDisp2Sampler FO4_LAND_DISPLACEMENT[2]
#		define TexLandTHDisp3Sampler FO4_LAND_DISPLACEMENT[3]
#		define TexLandTHDisp4Sampler FO4_LAND_DISPLACEMENT[3]
#		define TexLandTHDisp5Sampler FO4_LAND_DISPLACEMENT[3]
#		define SampTerrainParallaxSampler g_sLandMaterial[0]
#		include "ExtendedMaterials/ExtendedMaterials.hlsli"
#		include "FO4/ObjectParallax.hlsli"
#		include "FO4/TerrainParallax.hlsli"
#		undef PS_INPUT
#		undef TexColorSampler
#		undef TexLandColor2Sampler
#		undef TexLandColor3Sampler
#		undef TexLandColor4Sampler
#		undef TexLandColor5Sampler
#		undef TexLandColor6Sampler
#		undef TexLandTHDisp0Sampler
#		undef TexLandTHDisp1Sampler
#		undef TexLandTHDisp2Sampler
#		undef TexLandTHDisp3Sampler
#		undef TexLandTHDisp4Sampler
#		undef TexLandTHDisp5Sampler
#		undef FO4_LAND_DISPLACEMENT
#		undef SampTerrainParallaxSampler
// Lighting.hlsl:1134-1136.
#		define LANDSCAPE_PARALLAX_ENABLED                                 \
			(SharedData::extendedMaterialSettings.EnableTerrainParallax || \
				(SharedData::extendedMaterialSettings.EnableParallax && ((Permutation::ExtraFeatureDescriptor & Permutation::ExtraFeatureFlags::THLandHasDisplacement) != 0)))
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
#			include "FO4/TruePBR/Parallax.hlsli"
#		endif
#	endif

struct PS_INPUT
{
	float4 position: SV_POSITION;
#	if TESSELLATE_DISP_HEIGHT
	float2 uv: TEXCOORD0;
#	endif
#	if EYE && DISMEMBERMENT
	float2 cutCoord: TEXCOORD4;
#	endif
#	if TESSELLATE_DISP_HEIGHT
#		if VC
	float4 vertexColor: COLOR0;
#		endif
	float3 tangent: TEXCOORD1;
	float3 bitangent: TEXCOORD2;
	float3 normal: TEXCOORD3;
#	endif
#	if EYE && DISMEMBERMENT
	float2 dismemberWeight: TEXCOORD5;
#	endif
#	if TESSELLATE_DISP_HEIGHT
#		if PREPASS_MOTION_VECTOR
	float4 curr_pos_u: POSITION1;
	float4 tessellatedPosition: POSITION2;
#		endif
#	else
	float3 tangent: TEXCOORD0;
#		if FACE
	float faceMask: TEXCOORD6;
#		endif
	float3 bitangent: TEXCOORD1;
	float3 normal: TEXCOORD2;
	float4 curr_pos_u: TEXCOORD3;
	float4 prev_pos_v: TEXCOORD4;
#		if defined(FO4_WETNESS_MODEL_POSITION)
	// Right after the shared prefix, so it keeps the paired VS register.
	float3 wetModelPosition: TEXCOORD10;
#		endif
#		if VC
	float4 vertexColor: COLOR0;
#		endif
#		if defined(FO4_ENCODED_VERTEX_COLOR)
	float3 encodedColor: COLOR3;
#		endif
#		if defined(GRASS_LIGHTING) && GRASS
	// xyz is the blade's place in its patch in view space, w its model height.
	float4 canopyPosition: TEXCOORD5;
	float3 canopyUp: TEXCOORD6;
#		endif
#		if PIPBOY_SCREEN
	float3 pipboyView: TEXCOORD6;
#		endif
#		if DISMEMBERMENT_MEATCUFF
	float2 dismember: TEXCOORD6;
	float3 cuffRadial: TEXCOORD7;
	float3 cuffAxis: TEXCOORD8;
	float3 cuffNormal: TEXCOORD9;
#		endif
#	endif
#	if BONE_TINTING
	float4 boneTint: COLOR1;
#	endif
#	if INSTANCED || (EYE && COMBINED)
	nointerpolation uint instanceIndex: COLOR2;
#	endif
#	if LANDSCAPE
	float2 lodAlbedoUV: TEXCOORD6;
	float4 layerWeights: TEXCOORD7;
	float3 lodBlend: TEXCOORD8;
#	endif
#	if LOD_LANDSCAPE
	float2 lodUV: TEXCOORD9;
#	endif
	uint isFrontFace: SV_IsFrontFace;
};

struct PS_OUTPUT
{
	float4 albedo: SV_Target0;
#	if BLEND || defined(FO4_TERRAIN_BLENDING)
	float4 normalOct: SV_Target1;
#	else
	float2 normalOct: SV_Target1;
#	endif
	float4 material: SV_Target2;
	float4 auxA: SV_Target3;
#	if BLEND || defined(FO4_PREPASS_VERTEX_AO) || defined(FO4_TERRAIN_BLENDING)
	float4 specTint: SV_Target4;
#	else
	float3 specTint: SV_Target4;
#	endif
#	if PREPASS_MOTION_VECTOR
	float2 motionVec: SV_Target5;
#	endif
#	if defined(FO4_PREPASS_AUX)
	float4 aux: SV_Target6;
#	endif
#	if defined(FO4_PREPASS_RECORD)
	// F0 of the lit surface; alpha is the blend factor or the record id.
	float4 f0: SV_Target7;
#	endif
};

#	if EARLYDEPTH && !TREE_ANIM && !DISMEMBERMENT_MEATCUFF
[earlydepthstencil]
#	endif
	PS_OUTPUT main(PS_INPUT input) {
#	if defined(FO4_TERRAIN_BLENDING)
		PS_OUTPUT output = (PS_OUTPUT)0;
		float terrainBlendFactor = 1.0;
		[branch] if (TerrainBlendingPass != 0)
		{
			// The contact mask admits only pixels of this quad that take ground.
			const int2 pixel = input.position.xy;
			const uint packedSurface = FO4Contact::ContactSurface.Load(int3(pixel, 0));
			terrainBlendFactor = FO4Contact::UnpackBlend(packedSurface);
			// Data has one owner, with the blend as the ground's odds.
			[branch] if (TerrainBlendingPass == 2 && terrainBlendFactor <= FO4Contact::Odds(pixel.yx + 32))
			{
				discard;
				return output;
			}
			const FO4Contact::Surface surface = FO4Contact::Evaluate(pixel, FO4Contact::UnpackTilt(packedSurface), FO4Contact::Position(pixel), input.curr_pos_u.xyz, ContactLayout::QuadOf(input.position.z) * ContactLayout::QuadBytes);
			const GroundContact::Ground ground = surface.ground;
			const float2 fold = GroundContact::Fold(surface.flatNormal);
			const float2 uvPerUnit = FO4LandVertices::UvPerUnit();
			const float2 uvScale = uvPerUnit * exp2(SharedData::MipBias);
			GroundContact::UvDx = (surface.stepX.xy + fold * surface.stepX.z) * uvScale;
			GroundContact::UvDy = (surface.stepY.xy + fold * surface.stepY.z) * uvScale;
			const float2 sampleUv = ground.uv + fold * clamp(surface.height, 0.0, ContactLayout::Band) * uvPerUnit;

			const float3x3 frame = mul(GroundContact::FaceFrame(ground, surface.normal), (float3x3)ViewToWorld);
			input.tangent = float3(frame[0].x, frame[1].x, frame[2].x);
			input.bitangent = float3(frame[0].y, frame[1].y, frame[2].y);
			input.normal = float3(frame[0].z, frame[1].z, frame[2].z);
			input.position.z = FO4Contact::Depth(pixel);
			input.position.w = mul(-surface.toCamera, (float3x3)ViewToWorld).z;
			input.curr_pos_u = float4(surface.position, sampleUv.x);
			input.prev_pos_v = float4(surface.position, sampleUv.y);
#		if defined(FO4_WETNESS_MODEL_POSITION)
			input.wetModelPosition = surface.position;
#		endif
#		if VC
			input.vertexColor = float4(pow(abs(ground.color), 2.2), 1.0);
#		endif
#		if defined(FO4_ENCODED_VERTEX_COLOR)
			input.encodedColor = ground.color;
#		endif
			input.layerWeights = ground.weights;
			input.lodBlend = float3(surface.position.xy, 0.0);
			input.isFrontFace = 1;
		}
#	else
	PS_OUTPUT output;
#	endif
#	if defined(FO4_TRUE_PBR_BRANCH)
		// The flag, not the id, says the row is valid.
		TruePBRRecord::Row pbrRow = (TruePBRRecord::Row)0;
		[branch] if (FO4SharedData::EnabledTruePBR != 0 && (PrepassFeatureLane.y & 0xFFFF) != 0)
			pbrRow = TruePBRRecord::Records[PrepassFeatureLane.y & 0xFFFF];
		bool pbrSphereNormals = false;
#		if GRASS
		// RunGrass.hlsl:619-622; a tree key also sets Foliage, which is no switch.
		pbrSphereNormals = (pbrRow.flags & (TruePBRRecord::Foliage | TruePBRRecord::Tree)) == TruePBRRecord::Foliage;
		if ((pbrRow.flags & TruePBRRecord::Valid) != 0)
			pbrRow.flags = TruePBRRecord::GrassFlags(pbrRow.flags);
#		endif
		const bool pbrPixel = (pbrRow.flags & TruePBRRecord::Valid) != 0;
		const float3 pbrViewPosition = mul(input.curr_pos_u.xyz - ViewToWorld._14_24_34, (float3x3)ViewToWorld);
		// A blended draw writes no lobes, so it shades as an ordinary surface.
		const bool pbrThin = !BLEND && (pbrRow.flags & TruePBRRecord::ThinNormals) != 0;
		const bool pbrBackFace = pbrPixel && input.isFrontFace == 0;
		// Lighting.hlsl:1379-1403: the normalized fade flips at half its range.
		const bool pbrFlip = pbrBackFace && (pbrThin || pbrViewPosition.z < 5120.0) && !pbrSphereNormals;
#		if !BLEND
		const float3 pbrFaceNormal = PBR::GetThinSurfaceFaceNormal(pbrViewPosition, normalize(-pbrViewPosition), float3(0, 0, -1));
#		endif
#		if defined(FO4_TRUE_PBR_PARALLAX)
		// FO4: the host binds t4 only for draws that have a displacement texture.
		bool pbrParallax = pbrPixel && SharedData::extendedMaterialSettings.EnableParallax && (PrepassFeatureLane.w & PrepassLaneTexture::Displacement) != 0;
#			if GRASS
		pbrParallax = pbrParallax && pbrRow.displacementScale > 0.0;
#			endif
#		endif
#	elif defined(FO4_TRUE_PBR_LANDSCAPE)
	// FO4: one PBR layer shades the whole quad PBR, as upstream's cell.
	const uint2 pbrLandLane = asuint(SpecularParam2_row0.zw);
	TruePBRRecord::Row pbrLandRows[PrepassLandscapeLane::LayerCount];
	bool pbrPixel = false;
	[unroll] for (uint pbrLayer = 0; pbrLayer < PrepassLandscapeLane::LayerCount; ++pbrLayer)
	{
		const uint pbrLayerLane = FO4SharedData::EnabledTruePBR != 0 ? TruePBRPrepass::LandscapeLayerLane(pbrLandLane, pbrLayer) : 0;
		const uint pbrLayerId = pbrLayerLane & PrepassLandscapeLane::IdMask;
		pbrLandRows[pbrLayer] = (TruePBRRecord::Row)0;
		[branch] if (pbrLayerId != 0)
			pbrLandRows[pbrLayer] = TruePBRRecord::Records[pbrLayerId];
		pbrPixel = pbrPixel || (pbrLandRows[pbrLayer].flags & TruePBRRecord::Valid) != 0;
#		if defined(EMAT_LANDSCAPE)
		if (SharedData::extendedMaterialSettings.EnableParallax && (pbrLayerLane & PrepassLandscapeLane::DisplacementBit) != 0)
			Permutation::ExtraFeatureDescriptor |= (Permutation::ExtraFeatureFlags::THLand0HasDisplacement << pbrLayer) | Permutation::ExtraFeatureFlags::THLandHasDisplacement;
#		endif
	}
#	endif
#	if defined(EMAT_OBJECT) && defined(FO4_TRUE_PBR_BRANCH)
#		define FO4_PBR_PARALLAX pbrParallax
#	else
#		define FO4_PBR_PARALLAX false
#	endif
#	if defined(EXTENDED_MATERIALS)
		float parallaxShadow = 1.0;
#	endif
#	if defined(EMAT) || (defined(FO4_TRUE_PBR_BRANCH) && BLEND)
		float screenNoise = Random::InterleavedGradientNoise(input.position.xy, SharedData::FrameCount);
#	endif
#	if defined(LOD_BLENDING) && (LANDSCAPE || GRASS) && VC
		// FO4: vertex colors moved from Lighting/RunGrass; off keeps stock colors.
		if (FO4SharedData::EnabledLODBlending != 0) {
			if (SharedData::lodBlendingSettings.DisableTerrainVertexColors) {
				input.vertexColor.xyz = 1;
#		if defined(FO4_ENCODED_VERTEX_COLOR)
				input.encodedColor = 1;
#		endif
			}
#		if LANDSCAPE
			else
				input.vertexColor.xyz /= max(max(max(input.vertexColor.x, input.vertexColor.y), input.vertexColor.z), EPSILON_DIVISION);
#		endif
		}
#	endif

#	if GRASS && VC && defined(FO4_PREPASS_VERTEX_AO)
		// FO4: RunGrass:467-470 split; stock albedo while no consumer is on.
		float grassVertexAO = max(max(input.vertexColor.x, input.vertexColor.y), input.vertexColor.z);
		[branch] if (FO4SharedData::EnabledSkylighting != 0 || FO4SharedData::EnabledScreenSpaceGI != 0)
			input.vertexColor.xyz /= max(grassVertexAO, EPSILON_DIVISION);
#	endif

#	if TESSELLATE_DISP_HEIGHT
		float2 uv = input.uv;
#	else
	float2 uv = float2(input.curr_pos_u.w, input.prev_pos_v.w);
#	endif
#	if ADDITIONAL_ALPHA_MASK
		if (cb2_alpha_mask_params.y) {
			int2 ditherTexel = (int2)(input.position.xy % 4.0);
			float ditherValue = g_tDitherMask.Load(int3(ditherTexel, 0)).x;
			clip(cb2_alpha_mask_params.y * (0.5 - ditherValue) + cb2_alpha_mask_params.z - 0.5);
		}
		if (cb2_alpha_mask_params.w) {
			float maskAlpha = SAMPLE_MATERIAL(g_tAlphaMask, g_sAlphaMask, uv)
		                          .w;
			clip(cb2_alpha_mask_params.x - maskAlpha);
		}
#	endif
#	if LOD_LANDSCAPE && !BONE_TINTING
		float4 lodNoiseUV = (input.lodUV.xyxy + LandLODParamsPS.zwzw) * float4(0.000250, 0.000250, 0.000350, 0.000350);
		float3 lodColorNoise = g_tLodColorNoise.Sample(
												   g_sLodColorNoise, lodNoiseUV.xy)
	                               .xyz;
		float2 lodNormalNoiseXY = g_tLodNormalNoise.Sample(
													   g_sLodNormalNoise, lodNoiseUV.zw)
	                                  .xy;
		lodNormalNoiseXY = lodNormalNoiseXY * 2.0 - 1.0;
		lodColorNoise = lodColorNoise * (34.0 / 9.0) - 2.006;
#	endif
#	if DISMEMBERMENT_MEATCUFF && !GLOWMAP
		float3 tNorm = normalize(input.tangent);
		float3 bNorm = normalize(input.bitangent);
		float3 nGeom = normalize(input.normal);
#	endif
#	if defined(TERRAIN_VARIATION_MESH)
		// Lattice cell comes from the geometric UV, before the parallax block below rewrites uv.
		// FO4: the host flags eligible meshes in the lane.
		const bool applyMeshTV = (PrepassFeatureLane.x & PrepassLaneFlag::TerrainVariation) != 0 && FO4SharedData::EnabledTerrainVariation != 0 && SharedData::terrainVariationSettings.enableMeshSupport;
		StochasticOffsets meshOffset = (StochasticOffsets)0;
		[branch] if (applyMeshTV)
		{
			meshOffset = ComputeStochasticOffsetsMesh(uv, input.position.xy);
		}
#		define MESH_TV_SAMPLE(DEST, TEX, SAMP, UV)                                          \
			float4 DEST;                                                                     \
			[branch] if (applyMeshTV)                                                        \
			{                                                                                \
				DEST = StochasticEffectBias(TEX, SAMP, UV, meshOffset, SharedData::MipBias); \
			}                                                                                \
			else                                                                             \
			{                                                                                \
				DEST = SAMPLE_MATERIAL(TEX, SAMP, UV);                                       \
			}
#	else
#		if defined(EMAT_OBJECT)
	StochasticOffsets meshOffset = (StochasticOffsets)0;
	const bool applyMeshTV = false;
#		endif
#		define MESH_TV_SAMPLE(DEST, TEX, SAMP, UV) float4 DEST = SAMPLE_MATERIAL(TEX, SAMP, UV)
#	endif

#	if defined(EMAT)
		// FO4: tangent rows are view space; b12 c12-c14 hold view-to-world.
		float3x3 viewToWorld = (float3x3)ViewToWorld;
		float3 cameraPosition = ViewToWorld._14_24_34;
		float3 worldPosition = input.curr_pos_u.xyz;
		float3 viewPosition = mul(worldPosition - cameraPosition, viewToWorld);
		float3 viewDirection = normalize(cameraPosition - worldPosition);
		float3x3 tbnTr = transpose(mul(viewToWorld, float3x3(input.tangent, input.bitangent, input.normal)));
		tbnTr[0] = normalize(tbnTr[0]);
		tbnTr[1] = normalize(tbnTr[1]);
		tbnTr[2] = normalize(tbnTr[2]);
#		if defined(FO4_TRUE_PBR_BRANCH)
		if (pbrFlip)
			tbnTr = -tbnTr;
#		endif

#		if defined(FO4_WETNESS)
		float2 wetnessUv = uv;
#		endif
		const float parallaxShadowQuality = FO4Parallax::ShadowQuality(viewPosition.z);
		float2 surfaceHeight = float2(0.5, 0.0);
#		if defined(EMAT_LANDSCAPE)
		DisplacementParams displacementParams[6];
		displacementParams[0].DisplacementScale = 1.f;
		displacementParams[0].DisplacementOffset = 0.f;
		displacementParams[0].HeightScale = 1;
		displacementParams[0].FlattenAmount = 0;
#		else
		float mipLevel = 0;
		DisplacementParams displacementParams = FO4Parallax::ObjectParams(worldPosition, tbnTr[2], viewDirection,
			(PrepassFeatureLane.x & PrepassLaneFlag::ExtendedMaterials) != 0 || FO4_PBR_PARALLAX);
#		endif

#		if defined(EMAT_LANDSCAPE)
		float curvature = 0;
		float normalSmoothness = 0;
		float3 vertexNormal = tbnTr[2];
		if (SharedData::extendedMaterialSettings.EnableParallaxWarpingFix && LANDSCAPE_PARALLAX_ENABLED) {
			float3 ndx = ddx(vertexNormal);
			float3 ndy = ddy(vertexNormal);
			float3 fdx = ddx(worldPosition);
			float3 fdy = ddy(worldPosition);
			float fragSize = rcp(length(max(abs(fdx), abs(fdy))));
			float normalDelta = length(max(abs(ndx), abs(ndy))) * fragSize;
			float3 flatWorldNormal = normalize(-cross(fdx, fdy));
			normalSmoothness = saturate(1.0 - dot(vertexNormal, flatWorldNormal));
			curvature = sqrt(normalDelta);
			displacementParams[0].HeightScale = saturate(1.0 - curvature);
			displacementParams[0].FlattenAmount = (normalSmoothness + curvature);
		}
#		endif
#	endif

#	if defined(FO4_TRUE_PBR_BRANCH)
		const float2 geometricUv = uv;
#		if ALPHA_TEST
#			if VC && !TREE_ANIM
		const float pbrVertexAlpha = input.vertexColor.a;
#			else
		const float pbrVertexAlpha = 1.0;
#			endif
#		endif
#		if defined(FO4_TRUE_PBR_PARALLAX) && (ALPHA_TEST || BLEND)
		// Lighting.hlsl:2085,3877: test and blend alpha use uvOriginal.
		float4 pbrBase = 1.0;
		[branch] if (pbrParallax)
		{
			pbrBase = SAMPLE_MATERIAL(g_tAlbedo, g_sAlbedo, geometricUv);
#			if ALPHA_TEST
			// Cut texels leave before the parallax reads.
			clip(pbrBase.a * pbrVertexAlpha - EmissiveColor_row0.w);
#			endif
		}
#		endif
#		if defined(FO4_TRUE_PBR_PARALLAX) && GRASS
		[branch] if (pbrParallax)
		{
			uv += TruePBRParallax::GrassOffset(uv, input.curr_pos_u.xyz - ViewToWorld._14_24_34, pbrRow.displacementScale);
#			if ALPHA_TEST
			// RunGrass.hlsl:641-647: a shift out of the cutout is dropped.
			const float4 shiftedBase = SAMPLE_MATERIAL(g_tAlbedo, g_sAlbedo, uv);
			[flatten] if (shiftedBase.a * pbrVertexAlpha < EmissiveColor_row0.w)
				uv = geometricUv;
			else pbrBase.xyz = shiftedBase.xyz;
#			endif
		}
#		endif
#		if !BLEND
		float4 pbrCoatSample = 1.0;
#		endif
#		if !BLEND && !GRASS
		// Lighting.hlsl:1651-1658: the coat map is read before the march.
		[branch] if ((pbrRow.flags & TruePBRRecord::TwoLayer) != 0 && (PrepassFeatureLane.w & PrepassLaneTexture::Features0) != 0)
		{
			MESH_TV_SAMPLE(coatSample, g_tPbrFeatures0, g_sPbrFeatures0, geometricUv);
			pbrCoatSample = coatSample;
		}
#		endif
#		if defined(EMAT_OBJECT)
		TruePBRParallax::Relief pbrRelief = (TruePBRParallax::Relief)0;
#		endif
#	endif
#	if defined(EMAT_OBJECT)
#		if !TREE_ANIM && !MODELSPACENORMALS
		// FO4: needs height in _s alpha; a PBR record's _s slot holds RMAOS.
		[branch] if (SharedData::extendedMaterialSettings.EnableParallax && (PrepassFeatureLane.x & PrepassLaneFlag::ExtendedMaterials) != 0 && (PrepassFeatureLane.y & 0xFFFF) == 0)
		{
			displacementParams.HeightScale *= HeightScaleOf(g_tMaterial, g_sMaterial);
			[branch] if (displacementParams.HeightScale > 0.0)
			{
				mipLevel = ExtendedMaterials::GetMipLevel(uv, g_tMaterial);
#			if defined(FO4CS_SUBSTRATE)
				if (FO4SharedData::PresetParallax >= 0)
					mipLevel = max(0.0, mipLevel + float(FO4SharedData::PresetParallax) - 1.0);
#			endif
				uv = ExtendedMaterials::GetParallaxCoords(viewPosition.z, uv, mipLevel, viewDirection, tbnTr, screenNoise, g_tMaterial, g_sMaterial, 3, ExtendedMaterials::HeightSourceMeshParallax, displacementParams, applyMeshTV, meshOffset, surfaceHeight);
				[branch] if (SharedData::extendedMaterialSettings.EnableShadows && parallaxShadowQuality > 0.0)
				{
					float sh0;
#			if defined(TERRAIN_VARIATION_MESH)
					[branch] if (applyMeshTV) sh0 = StochasticHeightChannel(g_tMaterial, g_sMaterial, uv, mipLevel, 3, meshOffset);
					else sh0 = g_tMaterial.SampleLevel(g_sMaterial, uv, mipLevel).a;
#			else
					sh0 = g_tMaterial.SampleLevel(g_sMaterial, uv, mipLevel).a;
#			endif
					const float3 dirLightDirectionTS = mul(tbnTr, SharedData::DirLightDirection.xyz);
					parallaxShadow = ExtendedMaterials::GetParallaxSoftShadowMultiplier(uv, mipLevel, dirLightDirectionTS, sh0, g_tMaterial, g_sMaterial, 3, ExtendedMaterials::HeightSourceMeshParallax, parallaxShadowQuality, screenNoise, displacementParams, applyMeshTV, meshOffset);
				}
			}
		}
#		endif
#		if defined(FO4_TRUE_PBR_BRANCH)
		[branch] if (pbrParallax)
		{
#			if BLEND
			const float pbrCoatStrength = 1.0;
#			else
			const float pbrCoatStrength = pbrCoatSample.w;
#			endif
			pbrRelief = TruePBRParallax::Trace(pbrRow, PrepassFeatureLane.w, pbrCoatStrength, geometricUv, viewPosition.z, viewDirection, tbnTr,
				screenNoise, g_tNormalMap, g_sNormalMap, displacementParams, applyMeshTV, meshOffset);
			uv = pbrRelief.uv;
			surfaceHeight = pbrRelief.surfaceHeight;
		}
#		endif
#	endif

#	if LANDSCAPE
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
		const float2 geometricUv = uv;
#		endif
#		if defined(FO4_LANDSCAPE_SEAMS)
		LandscapeSeams::Load(input.curr_pos_u.xy + FrameBuffer::CameraPosAdjust.xy, input.layerWeights);
#		endif
#		if INSTANCED
		int landSlices[12] = g_bLandInstances[input.instanceIndex].layerSlices;
#		endif
#		if defined(TERRAIN_VARIATION) && !INSTANCED
		// FO4: a landscape tile spans 341.33 units, twice Skyrim's.
		StochasticOffsets sharedOffset = (StochasticOffsets)0;
		[branch] if (FO4SharedData::EnabledTerrainVariation != 0)
			sharedOffset = ComputeStochasticOffsets((input.curr_pos_u.xy + FrameBuffer::CameraPosAdjust.xy) * 0.5, input.position.xy);
#		elif defined(EMAT_LANDSCAPE)
		StochasticOffsets sharedOffset = (StochasticOffsets)0;
#		endif
#		if defined(EMAT_LANDSCAPE)
		// FO4: four layers, normalised as upstream does before the march.
		float landWeightSum = dot(input.layerWeights, 1.0) + dot(LandscapeSeams::ExtraWeights, 1.0);
		EMLandscapeInput landInput;
		landInput.LandBlendWeights1 = landWeightSum > 0.0 ? input.layerWeights / landWeightSum : input.layerWeights;
		landInput.LandBlendWeights2 = 0.0;
		landInput.WorldPosition = input.curr_pos_u;
#			if defined(FO4_TERRAIN_BLENDING)
		// The march follows the land's surface, not the object's.
		[branch] if (LANDSCAPE_PARALLAX_ENABLED && TerrainBlendingPass == 0)
#			else
		[branch] if (LANDSCAPE_PARALLAX_ENABLED)
#			endif
		{
			float mipLevels[6];
			float terrainMaxTexDim = 0.0;
			ExtendedMaterials::InitializeTerrainMipLevels(uv, mipLevels, terrainMaxTexDim);

			displacementParams[1] = displacementParams[0];
			displacementParams[2] = displacementParams[0];
			displacementParams[3] = displacementParams[0];
			displacementParams[4] = displacementParams[0];
			displacementParams[5] = displacementParams[0];
			[unroll] for (uint heightLayer = 0; heightLayer < 4; ++heightLayer)
			{
				float layerHeightScale = 0.0;
#			if defined(FO4_TRUE_PBR_LANDSCAPE)
				// FO4: the shared mip follows t8's size, which may be an RMAOS map's.
				[branch] if (pbrPixel)
					mipLevels[heightLayer] = ExtendedMaterials::GetMipLevel(uv, g_tLandMaterial[heightLayer]);
				// A PBR layer's t8 + i holds RMAOS, whose alpha is not height.
				[branch] if ((pbrLandRows[heightLayer].flags & TruePBRRecord::Valid) != 0)
				{
					[branch] if ((Permutation::ExtraFeatureDescriptor & (Permutation::ExtraFeatureFlags::THLand0HasDisplacement << heightLayer)) != 0)
					{
						layerHeightScale = pbrLandRows[heightLayer].displacementScale * FO4DepthScale;
						mipLevels[heightLayer] = TruePBRParallax::MipLevel(uv, g_tLandDisplacement[heightLayer]);
						// The trace sizes its texels by layer 0, so mip and size match.
						if (heightLayer == 0) {
							float2 displacementDims;
							g_tLandDisplacement[0].GetDimensions(displacementDims.x, displacementDims.y);
							terrainMaxTexDim = max(displacementDims.x, displacementDims.y);
						}
					}
				}
				else
#			endif
					[branch] if (SharedData::extendedMaterialSettings.EnableTerrainParallax)
						layerHeightScale = HeightScaleOf(g_tLandMaterial[heightLayer], g_sLandMaterial[heightLayer]);
				displacementParams[heightLayer].HeightScale *= layerHeightScale;
			}

			float weights[6];
			weights[0] = landInput.LandBlendWeights1.x;
			weights[1] = landInput.LandBlendWeights1.y;
			weights[2] = landInput.LandBlendWeights1.z;
			weights[3] = landInput.LandBlendWeights1.w;
			weights[4] = weights[5] = 0.0;

			const bool doTerrainPom = ExtendedMaterials::TerrainHasAnyDisplacement() &&
		                              ExtendedMaterials::TerrainMaxWeightedHeightScale(landInput, displacementParams) > 0.01;
			[branch] if (doTerrainPom)
			{
				ExtendedMaterials::FO4Terrain::Surface surface;
				uv = ExtendedMaterials::FO4Terrain::GetParallaxCoords(landInput, viewPosition.z, uv, mipLevels, terrainMaxTexDim, viewDirection, tbnTr, screenNoise, displacementParams, sharedOffset, surface, surfaceHeight, weights);
				// FO4: no G-buffer normal yet, so the geometric normal gates the sun angle.
				[branch] if (SharedData::extendedMaterialSettings.EnableShadows && dot(tbnTr[2], SharedData::DirLightDirection.xyz) > 0.0)
				{
					parallaxShadow = ExtendedMaterials::FO4Terrain::GetDirectionalShadow(surface, uv, mul(tbnTr, SharedData::DirLightDirection.xyz), parallaxShadowQuality, screenNoise);
				}
			}
			else if (SharedData::extendedMaterialSettings.EnableHeightBlending && viewPosition.z < 2048.0)
			{
				const float nearBlendToFar = smoothstep(1024.0 * 1024.0, 2048.0 * 2048.0, viewPosition.z * viewPosition.z);
				ExtendedMaterials::GetTerrainHeight(screenNoise, landInput, uv, mipLevels, displacementParams, sqrt(saturate(1.0 - nearBlendToFar)), landInput.LandBlendWeights1, landInput.LandBlendWeights2.xy, sharedOffset, weights);
			}

			if (SharedData::extendedMaterialSettings.EnableHeightBlending) {
				input.layerWeights = float4(weights[0], weights[1], weights[2], weights[3]);
#			if defined(FO4_LANDSCAPE_SEAMS)
				// Height blending covers the engine's layers; keep the borrowed share.
				const float engineWeight = dot(input.layerWeights, 1.0);
				[flatten] if (LandscapeSeams::Data.Valid != 0 && engineWeight > 0.0)
					input.layerWeights *= saturate(1.0 - dot(LandscapeSeams::ExtraWeights, 1.0)) / engineWeight;
#			endif
			}
		}
#		endif
#		if defined(FO4_TERRAIN_BLENDING) && defined(TERRAIN_VARIATION)
#			define SampleTerrain(TEX, SAMP, UV, OFFSET) SampleContactTerrain(TEX, SAMP, UV, OFFSET)
#		elif defined(FO4_TERRAIN_BLENDING)
#			define SampleTerrain(TEX, SAMP, UV, OFFSET) SampleContactTerrain(TEX, SAMP, UV)
#		elif defined(TERRAIN_VARIATION) && !INSTANCED
#			define SampleTerrain(TEX, SAMP, UV, OFFSET) SampleTerrainVariation(TEX, SAMP, UV, OFFSET)
#		else
#			define SampleTerrain(TEX, SAMP, UV, OFFSET) SAMPLE_MATERIAL(TEX, SAMP, UV)
#		endif
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
		float4 pbrLandRmaos = 0.0;
		float4 pbrLandGlint = 0.0;
		bool pbrLandHasGlint = false;
		// LightingLandscape.hlsli:35: normalized weights, faint tiles skipped.
		[branch] if (pbrPixel)
		{
			const float pbrWeightSum = dot(input.layerWeights, 1.0) + dot(LandscapeSeams::ExtraWeights, 1.0);
			input.layerWeights = pbrWeightSum > 0.0 ? input.layerWeights / pbrWeightSum : input.layerWeights;
			input.layerWeights = input.layerWeights > 0.01 ? input.layerWeights : 0.0;
		}
#		endif
		bool landColor = true;
		bool landData = true;
#		if defined(FO4_TERRAIN_BLENDING)
		// Each contact draw reads only what it writes; PBR decodes both at once.
		landColor = TerrainBlendingPass != 2;
		landData = TerrainBlendingPass != 1;
#			if defined(FO4_TRUE_PBR_LANDSCAPE)
		landColor = landColor || pbrPixel;
		landData = landData || pbrPixel;
#			endif
#		endif
		bool4 landActive = (input.layerWeights > 0.0);
		float3 landAlbedo = 0.0;
		float2 landMaterial = 0.0;
		float3 landNormal = 0.0;
		[unroll] for (int landLayer = 0; landLayer < 4; ++landLayer)
		{
			if (landActive[landLayer]) {
				float landWeight = input.layerWeights[landLayer];
#		if INSTANCED
				float3 landAlbedoUV = float3(uv, landSlices[landLayer * 3]);
				landAlbedo += landWeight * SAMPLE_MATERIAL(g_tLandAlbedo, g_sLandAlbedo, landAlbedoUV)
			                                   .xyz;
				float3 landNormalUV = float3(uv, landSlices[landLayer * 3 + 1]);
				float2 landNormalXY = SAMPLE_MATERIAL(g_tLandNormal, g_sLandNormal, landNormalUV)
			                              .xy;
#		else
				[branch] if (landColor)
					landAlbedo += landWeight * SampleTerrain(g_tLandAlbedo[landLayer], g_sLandAlbedo[landLayer], uv, sharedOffset).xyz;
				float2 landNormalXY = SampleTerrain(g_tLandNormal[landLayer], g_sLandNormal[landLayer], uv, sharedOffset).xy;
#		endif
				landNormalXY = landNormalXY * 2.0 - 1.0;
				float landNormalZ = sqrt(
					1.0 - min(dot(landNormalXY, landNormalXY), 1.0));
				landNormal += landWeight * float3(landNormalXY, landNormalZ);
#		if INSTANCED
				float3 landMaterialUV = float3(uv, landSlices[landLayer * 3 + 2]);
				landMaterial += landWeight * SAMPLE_MATERIAL(g_tLandMaterial, g_sLandMaterial, landMaterialUV)
			                                     .xy;
#		else
				float4 landMaterialSample = 0.0;
				[branch] if (landData)
					landMaterialSample = SampleTerrain(g_tLandMaterial[landLayer], g_sLandMaterial[landLayer], uv, sharedOffset);
				landMaterial += landWeight * landMaterialSample.xy;
#		endif
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
				// The lane rebinds a PBR layer's t8 + i with its RMAOS.
				[branch] if (pbrPixel)
				{
					pbrLandRmaos += landWeight * TruePBRPrepass::LandscapeLayerRmaos(landMaterialSample, pbrLandRows[landLayer]);
					// LightingLandscape.hlsli:52-55: only glint layers add parameters.
					if ((pbrLandRows[landLayer].flags & TruePBRRecord::Glint) != 0) {
						pbrLandGlint += landWeight * pbrLandRows[landLayer].glint;
						pbrLandHasGlint = true;
					}
				}
#		endif
			}
		}
#		if defined(FO4_LANDSCAPE_SEAMS)
		// Borrowed layers; parallax height stays on the engine's four.
		[unroll] for (uint seamLayer = 0; seamLayer < LandscapeSeams::ExtraLayers; ++seamLayer)
		{
			const float seamWeight = LandscapeSeams::ExtraWeights[seamLayer];
			[branch] if (seamWeight > 0.01)
			{
				[branch] if (landColor)
					landAlbedo += seamWeight * SampleTerrain(LandscapeSeams::Extras[seamLayer * 4], g_sLandAlbedo[0], uv, sharedOffset).xyz;
				const float2 seamNormalXY = SampleTerrain(LandscapeSeams::Extras[seamLayer * 4 + 1], g_sLandAlbedo[0], uv, sharedOffset).xy * 2.0 - 1.0;
				landNormal += seamWeight * float3(seamNormalXY, sqrt(1.0 - min(dot(seamNormalXY, seamNormalXY), 1.0)));
				float4 seamMaterial = 0.0;
				[branch] if (landData)
					seamMaterial = SampleTerrain(LandscapeSeams::Extras[seamLayer * 4 + 2], g_sLandAlbedo[0], uv, sharedOffset);
				landMaterial += seamWeight * seamMaterial.xy;
#			if defined(FO4_TRUE_PBR_LANDSCAPE)
				[branch] if (pbrPixel)
				{
					const uint seamRecord = LandscapeSeams::Record(seamLayer);
					TruePBRRecord::Row seamRow = (TruePBRRecord::Row)0;
					[branch] if (seamRecord != 0)
					{
						seamRow = TruePBRRecord::Records[seamRecord];
						seamMaterial = SampleTerrain(LandscapeSeams::Extras[seamLayer * 4 + 3], g_sLandAlbedo[0], uv, sharedOffset);
					}
					pbrLandRmaos += seamWeight * TruePBRPrepass::LandscapeLayerRmaos(seamMaterial, seamRow);
					if ((seamRow.flags & TruePBRRecord::Glint) != 0) {
						pbrLandGlint += seamWeight * seamRow.glint;
						pbrLandHasGlint = true;
					}
				}
#			endif
			}
		}
#		endif
#		undef SampleTerrain
		landAlbedo = PresetAlbedo(landAlbedo);
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
		const bool pbrLandGlints = pbrLandHasGlint && TruePBRGlint::LogDensity(pbrLandGlint) > 1.1;
		// Before the LOD blend and vertex color; the PBR path applies its own.
		const float3 pbrLandBase = landAlbedo;
#		endif
#		if LAND_LOD_BLEND && INSTANCED
		float3 landLodAlbedo = SAMPLE_MATERIAL(g_tLandLodAlbedo, g_sLandLodAlbedo, float3(input.lodAlbedoUV, g_bLandInstances[input.instanceIndex].lodSlice))
	                               .xyz;
#		elif LAND_LOD_BLEND
		float3 landLodAlbedo = SAMPLE_MATERIAL(g_tLandLodAlbedo, g_sLandLodAlbedo, input.lodAlbedoUV)
	                               .xyz;
#		endif
#		if LAND_LOD_BLEND
		landLodAlbedo = PresetAlbedo(landLodAlbedo);
#		endif
#		if defined(LOD_BLENDING) && LAND_LOD_BLEND
		// FO4: applied to the raw sampled LOD albedo; there is no ColorToLinear*VanillaDiffuseColorMult step here.
		if (FO4SharedData::EnabledLODBlending != 0)
			landLodAlbedo = pow(abs(landLodAlbedo), SharedData::lodBlendingSettings.LODTerrainGamma) * SharedData::lodBlendingSettings.LODTerrainBrightness;
#		endif
#		if LAND_LOD_BLEND
		float4 landNoiseUV = (input.lodBlend.xyxy + LandLODParamsPS.zwzw) * float4(0.000250, 0.000250, 0.000350, 0.000350);
		float3 landColorNoise = g_tLandColorNoise.Sample(
													 g_sLandColorNoise, landNoiseUV.xy)
	                                .xyz;
		landColorNoise = landColorNoise * (34.0 / 9.0) - 2.006;
		float3 landLodTangentRaw = cross(
			landNormal, cross(landNormal, float3(1.0, 0.0, 0.0)));
		float3 landLodBitangentRaw = cross(landNormal, landLodTangentRaw);
		float3 landLodTangent = normalize(landLodTangentRaw);
		float3 landLodBitangent = normalize(landLodBitangentRaw);
		float3 landLodAxis = normalize(landNormal);
		float2 landNoiseXY = g_tLandNormalNoise.Sample(
												   g_sLandNormalNoise, landNoiseUV.zw)
	                             .xy;
		landNoiseXY = landNoiseXY * 2.0 - 1.0;
		float landNoiseZ = sqrt(
			1.0 - min(dot(landNoiseXY, landNoiseXY), 1.0));
		float3 landNoiseVector = float3(landNoiseXY, landNoiseZ);
		float3 landLodNormal;
		landLodNormal.x = dot(landLodTangent, landNoiseVector);
		landLodNormal.y = dot(landLodBitangent, landNoiseVector);
		landLodNormal.z = dot(landLodAxis, landNoiseVector);
		landAlbedo = lerp(
			landAlbedo, landLodAlbedo * landColorNoise, input.lodBlend.z);
		landNormal = normalize(
			lerp(landNormal, landLodNormal, input.lodBlend.z));
		landMaterial = lerp(
			landMaterial, LandLODParamsPS.yx, input.lodBlend.z);
#		endif
#	elif EYE && COMBINED
	float4 albedoSample = SAMPLE_MATERIAL(g_tEyeAlbedo, g_sAlbedo, float3(uv, g_bEyeInstances[input.instanceIndex].textureSlices.x));
#	elif DISMEMBERMENT_MEATCUFF
	float4 albedoSample = SAMPLE_MATERIAL(g_tAlbedo, g_sAlbedo, uv);
#	elif defined(FO4_TRUE_PBR_PARALLAX) && GRASS && ALPHA_TEST
	// The cutout test already read the base color.
	float4 albedoSample = pbrBase;
	[branch] if (!pbrParallax)
		albedoSample = SAMPLE_MATERIAL(g_tAlbedo, g_sAlbedo, uv);
#	elif TEXTURE
	MESH_TV_SAMPLE(albedoSample, g_tAlbedo, g_sAlbedo, uv);
#	else
	float4 albedoSample = 1.0;
#	endif
#	if defined(FO4_TRUE_PBR_PARALLAX) && (ALPHA_TEST || BLEND)
		if (pbrParallax)
			albedoSample.a = pbrBase.a;
#	endif
#	if defined(FO4_TRUE_PBR_BRANCH) && ALPHA_TEST
		// Stock tests after the other maps; cut texels need none of them.
		clip(albedoSample.a * pbrVertexAlpha - EmissiveColor_row0.w);
#	endif
#	if !LANDSCAPE && !GRADIENT_REMAP
		// FO4 applies vertex colour before its skin soft light. Keep both
		// operations on the corrected diffuse, outside the material exponent.
		albedoSample.xyz = PresetAlbedo(albedoSample.xyz);
#	endif
#	if defined(LOD_BLENDING)
#		if LOD_LANDSCAPE && !BONE_TINTING
		// FO4: maps Skyrim's LODLANDSCAPE onto the prepass LOD terrain variant.
		if (FO4SharedData::EnabledLODBlending != 0)
			albedoSample.xyz = pow(abs(albedoSample.xyz), SharedData::lodBlendingSettings.LODTerrainGamma) * SharedData::lodBlendingSettings.LODTerrainBrightness;
#		elif !LANDSCAPE && !GRASS
		// FO4: object LOD has no technique define, so the lane carries it.
		if ((PrepassFeatureLane.x & PrepassLaneFlag::ObjectLOD) != 0 && FO4SharedData::EnabledLODBlending != 0)
			albedoSample.xyz = pow(abs(albedoSample.xyz), SharedData::lodBlendingSettings.LODObjectGamma) * SharedData::lodBlendingSettings.LODObjectBrightness;
#		endif
#	endif
#	if LOD_LANDSCAPE && !BONE_TINTING
		albedoSample.xyz *= lodColorNoise;
#	endif
#	if GRADIENT_REMAP && (!HAIR || ADDITIONAL_ALPHA_MASK)
#		if EYE && COMBINED
		float gradientU = pow(albedoSample.y, 1.0 / 2.2);
		float4 gradientSample = g_tEyeGradient.SampleLevel(
			g_sGradient,
			float3(gradientU,
				g_bEyeInstances[input.instanceIndex].gradientV,
				g_bEyeInstances[input.instanceIndex].gradientSlice),
			0.0);
#		else
#			if VC
		float gradientVcPow = pow(input.vertexColor.x, 1.0 / 2.2);
#			endif
		float gradientU = pow(albedoSample.y, 1.0 / 2.2);
#			if VC
		float gradientV = TintColor_row0.x - (1.0 - gradientVcPow);
#			else
		float gradientV = TintColor_row0.x;
#			endif
		float4 gradientSample = g_tGradient.SampleLevel(
			g_sGradient, float2(gradientU, gradientV), 0.0);
#		endif
		gradientSample.xyz = PresetAlbedo(gradientSample.xyz);
#	endif

#	if !LANDSCAPE
#		if DISMEMBERMENT_MEATCUFF
		float4 normalMapSample = SAMPLE_MATERIAL(g_tNormalMap, g_sNormalMap, uv);
#		elif EYE && COMBINED
		float4 normalMapSample = SAMPLE_MATERIAL(g_tEyeNormalMap, g_sNormalMap, float3(uv, g_bEyeInstances[input.instanceIndex].textureSlices.y));
#		elif TEXTURE
		MESH_TV_SAMPLE(normalMapSample, g_tNormalMap, g_sNormalMap, uv);
#		else
		float4 normalMapSample = 0.5;
#		endif
#		if defined(EMAT_OBJECT) && defined(FO4_TRUE_PBR_BRANCH)
		[branch] if (pbrParallax)
			parallaxShadow = TruePBRParallax::SunShadow(pbrRelief, normalMapSample.xyz, viewPosition.z, SharedData::DirLightDirection.xyz, tbnTr, screenNoise, applyMeshTV, meshOffset);
#		endif
#		if MODELSPACENORMALS
#			if FACE
		float3 modelNormal = normalMapSample.xzy * 2.0 - 1.0;
		float4 faceDetail = SAMPLE_MATERIAL(g_tFaceDetail, g_sFaceDetail, uv) * 2.0 - 1.0;
		float3 blendedModelNormal = lerp(
			modelNormal, faceDetail.xzy, input.faceMask);
#			else
		float3 nmRaw = normalMapSample.xyz * 2.0 - 1.0;
#			endif
#		else
		float2 nts_xy = normalMapSample.xy * 2.0 - 1.0;
		float nts_xy_lenSq = saturate(dot(nts_xy, nts_xy));
		float nts_z = sqrt(1.0 - nts_xy_lenSq);
#			if FACE
		float4 faceDetail = SAMPLE_MATERIAL(g_tFaceDetail, g_sFaceDetail, uv);
		float2 faceNormalXY = faceDetail.xy * 2.0 - 1.0;
		float faceNormalZ = sqrt(
			1.0 - saturate(dot(faceNormalXY, faceNormalXY)));
		float3 faceNormal = normalize(lerp(
			float3(0.0, 0.0, 1.0),
			float3(faceNormalXY, faceNormalZ),
			input.faceMask));
		nts_xy += faceNormal.xy;
		float3 normalizedFaceNts = normalize(float3(nts_xy, nts_z));
#			endif
#		endif
#	endif

#	if LANDSCAPE
		float auxRoughness = landMaterial.y;
#	elif !(HAIR && !BLEND) && !(GRADIENT_REMAP && HAIR && BLEND && !ADDITIONAL_ALPHA_MASK)
#		if DISMEMBERMENT_MEATCUFF
	float auxRoughness = SAMPLE_MATERIAL(g_tMaterial, g_sMaterial, uv).y;
	float materialX = SAMPLE_MATERIAL(g_tMaterial, g_sMaterial, uv).x;
#		elif EYE && COMBINED
	float4 materialSample = SAMPLE_MATERIAL(g_tEyeMaterial, g_sMaterial, float3(uv, g_bEyeInstances[input.instanceIndex].textureSlices.z));
#		elif TEXTURE
	MESH_TV_SAMPLE(materialSample, g_tMaterial, g_sMaterial, uv);
#		else
	float4 materialSample = float4(0.0, 1.0, 0.0, 0.0);
#		endif
#		if DISMEMBERMENT_MEATCUFF
#			if GRADIENT_REMAP
	auxRoughness *= gradientSample.w;
#			endif
#		else
#			if GRADIENT_REMAP
	float auxRoughness = materialSample.y * gradientSample.w;
#			else
	float auxRoughness = materialSample.y;
#			endif
#		endif
#	endif
// The cut cap carries its own surface; the measured emission guards each channel separately.
#	if EYE && DISMEMBERMENT
		bool dismembered = input.dismemberWeight.y > 0.0;
		if (dismembered) {
			auxRoughness = SAMPLE_MATERIAL(g_tCutMaterial, g_sCutMaterial, input.cutCoord).y;
		}
		if (dismembered) {
			materialSample.x = SAMPLE_MATERIAL(g_tCutMaterial, g_sCutMaterial, input.cutCoord).x;
		}
#	endif

#	if defined(FO4_TRUE_PBR_BRANCH)
#		if GRADIENT_REMAP
		const float3 pbrBaseSample = gradientSample.xyz;
#		else
		// Before the native vertex color multiply; the PBR decode has its own.
		const float3 pbrBaseSample = albedoSample.xyz;
#		endif
#	endif
#	if defined(GRASS_LIGHTING) && GRASS
		albedoSample.xyz *= SharedData::grassLightingSettings.BasicGrassBrightness;
#	endif
#	if VC
#		if LANDSCAPE
		landAlbedo *= input.vertexColor.xyz;
#		elif TREE_ANIM && ALPHA_TEST
		albedoSample.xyz *= input.vertexColor.xyz;
#		elif EYE && DISMEMBERMENT && BLEND
		albedoSample.a *= input.vertexColor.a;
#		elif EYE && DISMEMBERMENT_MEATCUFF && GRADIENT_REMAP
		albedoSample.a *= input.vertexColor.a;
#		elif HAIR && (BLEND || GRADIENT_REMAP)
		albedoSample.a *= input.vertexColor.a;
#		elif LOD_LANDSCAPE && !BONE_TINTING
		albedoSample.a *= input.vertexColor.a;
		albedoSample.xyz *= input.vertexColor.xyz;
#		else
		albedoSample *= input.vertexColor;
#		endif
#	endif
#	if MENU_SCREEN
		float3 menuOverlay = g_tMenuOverlay.Sample(g_sMenuOverlay, uv).xyz;
		albedoSample.xyz += menuOverlay;
#	endif
#	if SKIN_TINT
#		if ALPHA_TEST
		clip(albedoSample.a - EmissiveColor_row0.w);
#		endif
// The measured joint cell reaches this arm too, though it clears ADDITIONAL_ALPHA_MASK.
#		if ADDITIONAL_ALPHA_MASK || (EYE && (DISMEMBERMENT || DISMEMBERMENT_MEATCUFF))
		float3 skinBase = pow(albedoSample.xyz, 1.0 / 2.2);
		float3 skinColor = pow(TintColor.xyz, 1.0 / 2.2);
		bool3 useSkinLow = skinColor < 0.5;
		float3 doubledSkinBase = skinBase + skinBase;
		float3 skinLow = skinBase * skinBase;
		skinLow *= 1.0 - 2.0 * skinColor;
		skinLow = doubledSkinBase * skinColor + skinLow;
		float3 rootedSkinBase = sqrt(skinBase);
		float3 skinHigh = skinColor * 2.0 - 1.0;
		float3 inverseSkinColor = 1.0 - skinColor;
		inverseSkinColor = doubledSkinBase * inverseSkinColor;
		skinHigh = rootedSkinBase * skinHigh + inverseSkinColor;
		float3 skinResult = useSkinLow ? skinLow : skinHigh;
#		elif VC || ALPHA_TEST
		float3 skinBase = pow(albedoSample.xyz, 1.0 / 2.2);
		float3 rootedSkinBase = sqrt(skinBase);
		float3 skinColor = pow(TintColor.xyz, 1.0 / 2.2);
		float3 skinHigh = skinColor * 2.0 - 1.0;
		float3 skinLow = 1.0 - skinColor;
		float3 doubledSkinBase = skinBase + skinBase;
		skinBase *= skinBase;
		skinLow *= doubledSkinBase;
		skinHigh = rootedSkinBase * skinHigh + skinLow;
		skinLow = doubledSkinBase * skinColor + skinBase * (1.0 - 2.0 * skinColor);
		float3 skinResult = (skinColor < 0.5) ? skinLow : skinHigh;
#		else
		float3 skinBase = pow(albedoSample.xyz, 1.0 / 2.2);
		float3 skinColor = pow(TintColor.xyz, 1.0 / 2.2);
		float3 skinHigh = skinColor * 2.0 - 1.0;
		float3 skinLow = 1.0 - skinColor;
		float3 doubledSkinBase = skinBase + skinBase;
		skinLow *= doubledSkinBase;
		float3 rootedSkinBase = sqrt(skinBase);
		skinBase *= skinBase;
		skinHigh = rootedSkinBase * skinHigh + skinLow;
		skinLow = doubledSkinBase * skinColor + skinBase * (1.0 - 2.0 * skinColor);
		float3 skinResult = (skinColor < 0.5) ? skinLow : skinHigh;
#		endif
		skinResult = pow(skinResult, 2.2);
		albedoSample.xyz = lerp(
			albedoSample.xyz, skinResult, TintColor.w);
#	endif
#	if defined(FO4_SKIN)
		FO4Skin::LoadMaterial(PrepassFeatureLane, uv, g_sNormalMap);
		albedoSample.xyz = FO4Skin::BaseColor(albedoSample.xyz);
#	endif
#	if EYE && COMBINED
		float4 eyeParams =
			g_bEyeInstances[input.instanceIndex].alphaRefAndFlags;
#	endif
#	if ALPHA_TEST && !SKIN_TINT && !defined(FO4_TRUE_PBR_BRANCH)
#		if EYE && COMBINED
		clip(albedoSample.a - eyeParams.x);
#		else
		clip(albedoSample.a - EmissiveColor_row0.w);
#		endif
#	endif
#	if GRADIENT_REMAP && HAIR && !ADDITIONAL_ALPHA_MASK
#		if VC
		float gradientVcPow = pow(input.vertexColor.x, 1.0 / 2.2);
#		endif
#		if BLEND
		float gradientScale = albedoSample.y * 1.8;
#		endif
		float gradientU = pow(albedoSample.y, 1.0 / 2.2);
#		if VC
		float gradientV = TintColor_row0.x - (1.0 - gradientVcPow);
#		else
		float gradientV = TintColor_row0.x;
#		endif
		float4 gradientSample = g_tGradient.SampleLevel(
			g_sGradient, float2(gradientU, gradientV), 0.0);
		gradientSample.xyz = PresetAlbedo(gradientSample.xyz);
#		if BLEND
		gradientSample.xyz *= gradientScale;
		float4 materialSample = SAMPLE_MATERIAL(g_tMaterial, g_sMaterial, uv);
		float auxRoughness = materialSample.y * gradientSample.w;
#		endif
#	endif
#	if GLOWMAP && (!HAIR || BLEND)
		float4 glowMapSample = SAMPLE_MATERIAL(g_tGlowMap, g_sGlowMap, uv);
#	endif

#	if !DISMEMBERMENT_MEATCUFF || GLOWMAP
		float3 tNorm = normalize(input.tangent);
		float3 bNorm = normalize(input.bitangent);
		float3 nGeom = normalize(input.normal);
#	endif
#	if LANDSCAPE
		float3 nts = float3(landNormal.xy,
			(input.isFrontFace != 0) ? landNormal.z : -landNormal.z);
#	elif LOD_LANDSCAPE && !BONE_TINTING
#		if MODELSPACENORMALS
	float3 lodNormalBase = normalMapSample.xzy * 2.0 - 1.0;
#		else
	float3 lodNormalBase = float3(nts_xy, nts_z);
#		endif
	float lodNoiseZ = sqrt(
		1.0 - min(dot(lodNormalNoiseXY, lodNormalNoiseXY), 1.0));
	float3 lodNoiseVector = float3(lodNormalNoiseXY, lodNoiseZ);
	float3 lodTangent = cross(
		lodNormalBase, cross(lodNormalBase, float3(1.0, 0.0, 0.0)));
	float3 lodBitangent = cross(lodNormalBase, lodTangent);
	float3 nts;
	nts.y = dot(normalize(lodBitangent), lodNoiseVector);
	nts.x = dot(normalize(lodTangent), lodNoiseVector);
	float lodSignedZ = dot(normalize(lodNormalBase), lodNoiseVector);
	nts.z = (input.isFrontFace != 0) ? lodSignedZ : -lodSignedZ;
#	elif MODELSPACENORMALS
#		if FACE
	float signedModelNormalZ = (input.isFrontFace != 0) ? blendedModelNormal.z : -blendedModelNormal.z;
	float3 nts = float3(blendedModelNormal.xy, signedModelNormalZ);
#		else
	float3 nts = float3(nmRaw.x, nmRaw.z,
		(input.isFrontFace != 0) ? nmRaw.y : -nmRaw.y);
#		endif
#	else
#		if FACE
	float signedFaceNtsZ = (input.isFrontFace != 0) ? normalizedFaceNts.z : -normalizedFaceNts.z;
	float3 nts = float3(normalizedFaceNts.xy, signedFaceNtsZ);
#		else
	float3 nts = float3(nts_xy, (input.isFrontFace != 0) ? nts_z : -nts_z);
#		endif
#	endif
#	if defined(FO4_TRUE_PBR_BRANCH)
		if (pbrPixel)
#		if MODELSPACENORMALS
			nts = pbrFlip ? -nmRaw.xzy : nmRaw.xzy;
#		else
			nts = float3(nts_xy, nts_z) * (pbrFlip ? -1.0 : 1.0);
#		endif
#	endif
#	if defined(FO4_SKIN) && !MODELSPACENORMALS
		const float3 skinBaseNormal = nts;
		FO4Skin::ApplyDetail(nts, uv, FO4_SKIN_FACE, g_sNormalMap);
#	endif
#	if DISMEMBERMENT_MEATCUFF
		float axisX;
		float axisY;
		float axisZ;
		bool outsideCuff =
			input.dismember.x < 0.0 || input.dismember.x > 10.0;
#		if !defined(OG)
		// OG-era compilation rejects attributed branches containing cuff samples.
		[branch]
#		endif
			if (outsideCuff)
		{
			axisX = dot(tNorm, nts);
			axisY = dot(bNorm, nts);
			axisZ = dot(nGeom, nts);
			clip(-1.0);
		}
		else
		{
			float cuffProjection =
				dot(cb2_cut_tangent.xyz, input.cuffRadial) * 0.5 + 0.5;
			bool cuffPositiveSide =
				dot(cb2_cut_bitangent.xyz, input.cuffRadial) > 0.0;
			float4 cuffCoordinates;
			cuffCoordinates.x = cuffProjection * 0.5;
			cuffCoordinates.z = input.dismember.x * 0.1;
			cuffCoordinates.w = cuffProjection * -0.5 + 1.0;
			float2 cuffNormalUV = cuffPositiveSide ? cuffCoordinates.xz : cuffCoordinates.wz;
			float2 cuffSurfaceUV = 1.0 - cuffNormalUV;
#		if GRADIENT_REMAP
			gradientSample =
				SAMPLE_MATERIAL(g_tCutAlbedo, g_sCutAlbedo, cuffSurfaceUV);
			albedoSample = gradientSample;
			gradientSample.xyz = PresetAlbedo(gradientSample.xyz);
#		else
			albedoSample = SAMPLE_MATERIAL(g_tCutAlbedo, g_sCutAlbedo, cuffSurfaceUV);
			albedoSample.xyz = PresetAlbedo(albedoSample.xyz);
#		endif
			auxRoughness =
				SAMPLE_MATERIAL(g_tCutMaterial, g_sCutMaterial, cuffSurfaceUV).y;
			materialX =
				SAMPLE_MATERIAL(g_tCutMaterial, g_sCutMaterial, cuffSurfaceUV).x;
			float2 cutNtsXY = SAMPLE_MATERIAL(g_tCutNormalMap, g_sCutNormalMap, cuffNormalUV)
		                              .xy *
		                          2.0 -
		                      1.0;
			float cutNtsZ = sqrt(1.0 - dot(cutNtsXY, cutNtsXY));
			float3 cutNts = float3(cutNtsXY, cutNtsZ);
#		if MODELSPACENORMALS
			float3 cutModelNormal = cutNts.y * input.cuffNormal;
			cutModelNormal =
				cutNts.x * input.cuffAxis + cutModelNormal;
			cutModelNormal =
				cutNts.z * input.cuffRadial + cutModelNormal;
			cutNts = normalize(cutModelNormal);
#		endif
			axisX = dot(tNorm, cutNts);
			axisY = dot(bNorm, cutNts);
			axisZ = dot(nGeom, cutNts);
		}
#	else
	float axisX = dot(tNorm, nts);
	float axisY = dot(bNorm, nts);
	float axisZ = dot(nGeom, nts);
#	endif
#	if defined(FO4_SKIN) || defined(FO4_WETNESS)
	// FO4: tessellated rows hold the view-projection basis, others the view's.
#		if TESSELLATE_DISP_HEIGHT
		float3x3 worldToShading = (float3x3)WorldToClip;
		float3x3 shadingToWorld = FO4Wetness::InverseBasis(worldToShading);
#		else
		float3x3 worldToShading = (float3x3)WorldToView;
		float3x3 shadingToWorld = (float3x3)ViewToWorld;
#		endif
#	endif
#	if defined(FO4_SKIN) && MODELSPACENORMALS
		const float3 skinBaseNormal = float3(axisX, axisY, axisZ);
		float3 skinNormal = skinBaseNormal;
		FO4Skin::ApplyDetail(skinNormal, worldToShading, shadingToWorld, input.curr_pos_u.xyz, uv, FO4_SKIN_FACE, g_sNormalMap);
		axisX = skinNormal.x;
		axisY = skinNormal.y;
		axisZ = skinNormal.z;
#	endif
// The cut normal is oriented by a constant cap frame, not the interpolated one.
#	if EYE && DISMEMBERMENT
		if (dismembered) {
			float2 cutNtsXY = SAMPLE_MATERIAL(g_tCutNormalMap, g_sCutNormalMap, input.cutCoord)
		                              .xy *
		                          2.0 -
		                      1.0;
			float3 cutNts = float3(cutNtsXY, sqrt(1.0 - dot(cutNtsXY, cutNtsXY)));
			axisX = dot(cb2_cut_tangent.xyz, cutNts);
			axisY = dot(WetnessControl_Spec2.xyz, cutNts);
			axisZ = dot(WetnessControl_Spec3_row0.xyz, cutNts);
		}
#	endif
#	if defined(GRASS_LIGHTING) && GRASS
		// FO4: the height comes per draw; Skyrim's grass constants carry it.
		const float canopyHeight = asfloat(PrepassFeatureLane.z);
		const float canopyVisibility = GrassLighting::GetCanopyVisibility(canopyHeight > 0.0 ? saturate(input.canopyPosition.w / canopyHeight) : 1.0);
		const float3 clumpNormal = normalize(input.canopyPosition.xyz + input.canopyUp * max(0.5 * abs(canopyHeight), 0.5));
		float clumpCode = 0.0;
#		if defined(FO4_TRUE_PBR_BRANCH)
		// RunGrass.hlsl:678: authored sphere normals take no clump shading.
		[branch] if (!pbrSphereNormals)
#		endif
		{
			const float3 clumpAxes = GrassLighting::GetClumpBlendedNormal(normalize(float3(axisX, axisY, axisZ)), clumpNormal);
			axisX = clumpAxes.x;
			axisY = clumpAxes.y;
			axisZ = clumpAxes.z;
			clumpCode = FO4GrassLighting::EncodeClump(mul((float3x3)ViewToWorld, clumpNormal), Random::InterleavedGradientNoise(input.position.xy, SharedData::FrameCount));
		}
#	endif
#	if defined(FO4_WETNESS)
		FO4Wetness::Inputs wetInputs;
		// FO4: menu item previews run this shader with their own camera.
		wetInputs.inWorld = all(WorldToClip[3].xyz == FrameBuffer::CameraViewProj[3].xyz);
#		if EYE
		// Faces and stumps set EYE; they take a film only for the skin lobes.
		wetInputs.inWorld = wetInputs.inWorld && FO4Skin::Enabled();
#		endif
		wetInputs.wetness = WorldWetnessAndRainTransition.x;
#		if TESSELLATE_DISP_HEIGHT && !PREPASS_MOTION_VECTOR
		wetInputs.worldPosition = FO4Forward::WorldPosition(input.position.xyz);
#		else
		wetInputs.worldPosition = input.curr_pos_u.xyz;
#		endif
		wetInputs.viewDepth = input.position.w;
		wetInputs.shadingNormal = normalize(mul(shadingToWorld, float3(axisX, axisY, axisZ)));
#		if MODELSPACENORMALS
		wetInputs.vertexNormal = wetInputs.shadingNormal;
#		else
		// Basis column 2 is the geometric normal; back faces flip it as nts.z.
		float3 wetVertexNormal = normalize(mul(shadingToWorld, float3(input.tangent.z, input.bitangent.z, input.normal.z)));
		wetInputs.vertexNormal = input.isFrontFace != 0 ? wetVertexNormal : -wetVertexNormal;
#		endif
		wetInputs.firstPerson = FO4Depth::IsFirstPerson(input.position.z);
#		if defined(FO4_WETNESS_MODEL_POSITION)
		// FO4: rigid gun parts move with the view, so their beads ride the model too.
		wetInputs.attachToModel = FO4_WETNESS_SKINNED || wetInputs.firstPerson;
		wetInputs.modelPosition = wetInputs.attachToModel ? input.wetModelPosition : wetInputs.worldPosition;
#		else
		wetInputs.modelPosition = wetInputs.worldPosition;
		wetInputs.attachToModel = false;
#		endif
#		if defined(FO4_TRUE_PBR_BRANCH)
		const bool pbrHair = pbrPixel && (pbrRow.flags & TruePBRRecord::HairMarschner) != 0;
		wetInputs.hair = pbrHair && !BLEND;
#		else
		wetInputs.hair = HAIR && !BLEND;
#		endif
		wetInputs.skin = FO4_WETNESS_SKIN || wetInputs.hair;
#		if defined(FO4_SKIN) && FACE
		// Super mutant and synth bodies take the cloth film, so the face follows.
		wetInputs.skin = (PrepassFeatureLane.x & PrepassLaneFlag::FaceOnlySkin) == 0;
#		endif
		wetInputs.puddles = FO4_WETNESS_PUDDLES && !wetInputs.firstPerson;
		wetInputs.rainFlow = FO4_WETNESS_RAIN_FLOW;
#		if defined(EMAT)
		wetInputs.parallaxOffset = WetnessEffects::GetParallaxSampleOffset(uv - wetnessUv, ddx(wetnessUv), ddy(wetnessUv), surfaceHeight.y);
		wetInputs.surfaceHeight = surfaceHeight;
#		else
		wetInputs.parallaxOffset = 0.0;
		wetInputs.surfaceHeight = float2(0.5, 0.0);
#		endif
		wetInputs.waterNormal = wetInputs.shadingNormal;
		wetInputs.wetnessAdd = 0.0;
#		if defined(FO4_SKIN) || defined(FO4_MESH_WETNESS)
#			if defined(FO4_SKIN)
		float droplets = 0.0;
#			endif
		[branch] if (FO4Skin::Enabled() && FO4Wetness::Enabled())
		{
			float2 actorWetness = 0.0;
#			if defined(FO4_ACTOR_WETNESS)
			actorWetness = FO4Skin::GetActorWetness(PrepassFeatureLane.w, wetInputs.worldPosition.z + FrameBuffer::CameraPosAdjust.z, wetInputs.shadingNormal);
#			endif
#			if defined(FO4_MESH_WETNESS)
#				if defined(FO4_TRUE_PBR_BRANCH)
			// Lighting.hlsl:2823: metal does not sweat.
			actorWetness.x *= pbrPixel ? 1.0 - saturate(TruePBRPrepass::ScaleRmaos(materialSample, pbrRow).y) : 1.0;
#				endif
			wetInputs.wetnessAdd = FO4Skin::MeshWetness(actorWetness, HAIR || wetInputs.hair);
#			else
			droplets = FO4Skin::Droplets(uv, FO4_SKIN_FACE, actorWetness);
#				if MODELSPACENORMALS
			const float3x3 skinBasis = Skin::SurfaceBasis(input.curr_pos_u.xyz, normalize(mul(shadingToWorld, skinBaseNormal)), uv);
			const float3 skinTangentNormal = mul(skinBasis, normalize(mul(shadingToWorld, skinNormal)));
			const float3 dropletNormal = mul(FO4Skin::DropletNormal(float3(0.0, 0.0, 1.0), skinTangentNormal, droplets, uv), skinBasis);
#				else
			const float3 dropletAxes = mul(float3x3(tNorm, bNorm, nGeom), FO4Skin::DropletNormal(skinBaseNormal, nts, droplets, uv));
			const float3 dropletNormal = normalize(mul(shadingToWorld, dropletAxes));
#				endif
			wetInputs.waterNormal = normalize(lerp(wetInputs.shadingNormal, dropletNormal, saturate(droplets)));
#				if EYE && DISMEMBERMENT
			// The cut cap has its own normal.
			wetInputs.waterNormal = dismembered ? wetInputs.shadingNormal : wetInputs.waterNormal;
#				endif
#			endif
		}
#		endif
		FO4Wetness::Surface wet = FO4Wetness::Resolve(wetInputs);
#		if defined(FO4_SKIN)
		[branch] if (FO4Skin::Enabled())
			FO4Wetness::StoreFilm(wet, wetInputs.shadingNormal, FO4Skin::WetResponse(), droplets);
#		endif
#	else
	FO4Wetness::Surface wet = FO4Wetness::Native(WorldWetnessAndRainTransition.x);
#	endif
#	if LANDSCAPE
		float4 landFlags = max(WetnessControl_Spec, 0.0) * input.layerWeights.x + max(WetnessControl_Spec1, 0.0) * input.layerWeights.y;
		landFlags += max(WetnessControl_Spec2, 0.0) * input.layerWeights.z;
		landFlags += max(WetnessControl_Spec3, 0.0) * input.layerWeights.w;
#		if defined(FO4_LANDSCAPE_SEAMS)
		landFlags += LandscapeSeams::Wetness();
#		endif
		float fadeScale = wet.albedo * landFlags.w;
#	elif !(EYE && COMBINED)
	float fadeScale = WetnessControl_Spec.w * wet.albedo;
#	endif

#	if !HAIR || BLEND
#		if INSTANCED && !LANDSCAPE
		InstanceRecord instanceRecord = cb13_instances[input.instanceIndex];
#		elif !(EYE && COMBINED)
		float2 anchor = SpecularParam.xy;
		float2 target = SpecularParam2_row0.xy;
		bool2 svScrolls = (target >= 0.0);
		float2 delta = target - anchor;
		float2 svRaw = wet.specular.xx * delta + anchor;
		float2 sval = svScrolls ? (svRaw * anchor) : anchor;
#		endif

#		if LANDSCAPE
		float landZ = saturate(landFlags.z);
		float matZxFade = landZ * wet.specular;
		float2 landAux = float2(landFlags.y, landFlags.x);
		bool2 landAuxPinned = (landAux == -1.0);
		float2 landAuxGate = landAuxPinned ? 0.0 : wet.specular.xx;
		float matZxComp = mad(
			-wet.specular,
			landZ,
			1.0);
		float lerpedMatX = landMaterial.x * matZxComp + matZxFade;
		float2 landSval = lerp(sval, landAux, landAuxGate);
#		elif EYE && COMBINED
		float eyeZ = saturate(eyeParams.w);
		float matZxFade = eyeZ * wet.specular;
		float2 eyeAux = float2(eyeParams.z, eyeParams.y);
		bool2 eyeAuxPinned = (eyeAux == -1.0);
		float2 eyeAuxGate = eyeAuxPinned ? 0.0 : wet.specular.xx;
		float matZxComp = mad(
			-wet.specular,
			eyeZ,
			1.0);
#			if DISMEMBERMENT_MEATCUFF
		float lerpedMatX = materialX * matZxComp + matZxFade;
#			else
		float lerpedMatX = materialSample.x * matZxComp + matZxFade;
#			endif
		float4 eyeScroll = g_bEyeInstances[input.instanceIndex].scroll;
		float2 eyeSval = lerp(eyeScroll.xy, eyeAux, eyeAuxGate);
#		else
		float matZxFade = wet.specular * WetnessControl_Spec.z;
		float matZxComp = mad(
			-WetnessControl_Spec.z,
			wet.specular,
			1.0);
#			if DISMEMBERMENT_MEATCUFF
		float lerpedMatX = materialX * matZxComp + matZxFade;
#			else
		float lerpedMatX = materialSample.x * matZxComp + matZxFade;
#			endif
#		endif

#		if LANDSCAPE
		output.auxA.x = auxRoughness * landSval.x;
		output.auxA.y = lerpedMatX * landSval.y;
#		elif EYE && COMBINED
		output.auxA.x = auxRoughness * eyeSval.x;
		output.auxA.y = lerpedMatX * eyeSval.y * g_bEyeInstances[input.instanceIndex].scroll.y;
#		elif INSTANCED
		output.auxA.x = auxRoughness * instanceRecord.rows[7].x;
		output.auxA.y = lerpedMatX * instanceRecord.rows[7].y;
#		else
		output.auxA.x = auxRoughness * sval.x;
		output.auxA.y = lerpedMatX * sval.y;
#		endif
#	endif

		float3 nWorldFromTBN = normalize(float3(axisX, axisY, min(axisZ, 0.0)));
#	if defined(FO4_TRUE_PBR_BRANCH) || defined(FO4_TRUE_PBR_LANDSCAPE)
		// Visible normals can tilt past the view axis; upstream keeps the sign.
		if (pbrPixel)
			nWorldFromTBN = normalize(float3(axisX, axisY, axisZ));
#		if defined(FO4_TRUE_PBR_BRANCH) && !BLEND
		const float3 pbrNormalDx = ddx(nWorldFromTBN);
		const float3 pbrNormalDy = ddy(nWorldFromTBN);
#		endif
#	endif
#	if defined(FO4_WETNESS)
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
		const bool pbrHair = false;
#		endif
#		if defined(FO4_TRUE_PBR_BRANCH) || defined(FO4_TRUE_PBR_LANDSCAPE)
#			if BLEND
		const bool pbrFilm = false;
#			elif LANDSCAPE
		const bool pbrFilm = pbrPixel && wet.filmGloss > 0.0 && !pbrLandGlints;
#			else
		// Pixels without lobes have the bytes for upstream's own water lobe.
		const bool pbrFilm = pbrPixel && wet.filmGloss > 0.0 && (pbrHair || (pbrRow.flags & TruePBRRecord::ShadedLobes) == 0);
#			endif
		// PBR hair stores its strand direction here, which takes no ripples.
		[branch] if (pbrPixel)
			nWorldFromTBN = wet.water && !pbrHair && !pbrFilm ? FO4Wetness::FilmNormal(wet, worldToShading) : nWorldFromTBN;
		else
#		endif
			FO4Wetness::ApplyFilmNormal(wet, worldToShading, nWorldFromTBN);
#	endif
#	if BLEND
		output.normalOct.z = -nWorldFromTBN.z;
#	endif
		float octZ = sqrt(nWorldFromTBN.z * -8.0 + 8.0);
		output.normalOct.xy = nWorldFromTBN.xy / octZ.xx + 0.5;
#	if defined(FO4_TRUE_PBR_BRANCH) || defined(FO4_TRUE_PBR_LANDSCAPE)
		if (pbrPixel)
			output.normalOct.xy = FO4GBuffer::EncodeViewNormal(nWorldFromTBN);
#	endif
#	if !HAIR || BLEND
#		if INSTANCED && !LANDSCAPE
		output.auxA.z = 0.01 * instanceRecord.rows[7].w;
#		elif EYE && COMBINED
		output.auxA.z = g_bEyeInstances[input.instanceIndex].scroll.w * 0.01;
#		else
		output.auxA.z = SpecularParam.w * 0.01;
#		endif
#	endif

#	if EYE && COMBINED
		float eyeMaterialIndex = g_bEyeMaterials[input.instanceIndex].materialIndex;
		output.material.z = sqrt(
			g_bEyeInstances[input.instanceIndex].smoothness * 0.02);
#	else
	float matGate = (cb2_material_id_and_smoothness.w < 0.0) ? 0.0 : wet.specular;
	bool matUseSpan = cb2_material_id_and_smoothness.y;
	float matSpan = cb2_material_id_and_smoothness.w - cb2_material_id_and_smoothness.z;
	float matVal = matUseSpan ? (matGate * matSpan + cb2_material_id_and_smoothness.z) : (matGate * cb2_material_id_and_smoothness.w);
#		if defined(FO4_WETNESS) && (!HAIR || BLEND)
	FO4_VANILLA_FILM FO4Wetness::ApplyFilm(wet, matVal, output.auxA.x, output.auxA.y);
#		endif
	output.material.z = sqrt(matVal * 0.02);
#	endif

#	if LANDSCAPE
		output.material.x = wet.standingWater ? FO4GBufferViews::StandingWaterMask : (wet.specular != 0.0) ? WetnessControl_Reflect.x :
	                                                                                                         0.0;
#		ifdef EFFECTS11_WET
		if (!wet.standingWater && !FO4SharedData::PresetPuddles)
			output.material.x = 0.0;
#		endif
#	else
	bool bitB = WetnessControl_Spec.x;
	bool bitA = WetnessControl_Spec.y && wet.specular;
#		ifdef EFFECTS11_WET
	bitA = bitA && FO4SharedData::PresetPuddles;
#		endif
	output.material.x = wet.standingWater ? FO4GBufferViews::StandingWaterMask : (bitB || bitA) ? 1.0 :
	                                                                                              0.0;
#	endif
#	if defined(VANILLA_PBR) && !EYE && !HAIR
	// FO4: rain raises these values, so compare them with the dry material's.
#		if LANDSCAPE
		float drySpecular = landMaterial.x;
#		elif DISMEMBERMENT_MEATCUFF
		float drySpecular = materialX;
#		else
		float drySpecular = materialSample.x;
#		endif
#		if INSTANCED && !LANDSCAPE
		drySpecular *= instanceRecord.rows[7].y;
#		else
		drySpecular *= svScrolls.y ? anchor.y * anchor.y : anchor.y;
#		endif
		float dryStrength = matUseSpan ? cb2_material_id_and_smoothness.z : 0.0;
		[branch] if (!wet.standingWater && drySpecular * dryStrength < output.auxA.y * matVal * Random::InterleavedGradientNoise(input.position.xy, SharedData::FrameCount))
			output.material.x = FO4GBufferViews::MarkWetReflection(output.material.x);
#	endif

#	if EYE && COMBINED
		output.material.y = eyeMaterialIndex * (1.0 / 255.0);
		output.material.w = saturate(eyeMaterialIndex);
#	else
	output.material.y = cb2_material_id_and_smoothness.x * (1.0 / 255.0);
	output.material.w = saturate(cb2_material_id_and_smoothness.x);
#	endif
#	if defined(WETNESS_EFFECTS) && !BLEND
	// FO4: MRT2.w has no native reader; blends keep it as their blend factor.
#		if HAIR
		output.material.w = wet.filmGloss;
#		else
		output.material.w = wet.lightScale;
#		endif
#	endif

#	if HAIR && !BLEND
		float3 hairMaterialVector = SAMPLE_MATERIAL(g_tHairMaterial, g_sHairMaterial, uv)
	                                        .xyz *
	                                    2.0 -
	                                1.0;
		float3 hairVector = normalize(hairMaterialVector);
		float3 hairDirection = float3(dot(tNorm, hairVector), dot(bNorm, hairVector), dot(nGeom, hairVector));
		FO4_HAIR_ORIENT_STRAND(hairDirection, nWorldFromTBN, uv, g_sAlbedo);
		output.auxA.xyz = ShaderFixes::EncodeHairDirection(hairDirection);
#	endif

#	if PIPBOY_SCREEN && ADDITIONAL_ALPHA_MASK
		bool bypassFade = (WetnessControl_Spec.w == -1.0);
		float alphaFade = bypassFade ? 1.0 : (1.0 - fadeScale);
#	endif

#	if PIPBOY_SCREEN
		float3 pipboyView = normalize(-input.pipboyView);
		float3 pipboyNormal = float3(axisX, axisY, axisZ);
		float2 pipboyOffset = -pipboyView.xy / dot(pipboyView, pipboyNormal);
		pipboyOffset = (pipboyOffset + pipboyNormal.xy * 2.0) * PipboyParams.x;
		float2 pipboyUV = uv + float2(pipboyOffset.x, -pipboyOffset.y) * PipboyParams.y;
		float3 pipboySample = pow(g_tPipboyScreen.Sample(
													 g_sPipboyScreen, pipboyUV)
									  .xyz,
			2.2);
#		if ADDITIONAL_ALPHA_MASK
		output.albedo.xyz = albedoSample.xyz * alphaFade + pipboySample * PipboyParams.z;
#		endif
#	endif

#	if GLOWMAP && (!HAIR || BLEND)
#		if PIPBOY_SCREEN
		output.specTint.xyz = EmissiveColor_row0.xyz * glowMapSample.xyz;
#		else
		output.specTint.xyz = glowMapSample.xyz * EmissiveColor_row0.xyz;
#		endif
#	elif INSTANCED && !LANDSCAPE
	output.specTint.xyz = instanceRecord.rows[8].xyz;
#	elif EYE && COMBINED
	output.specTint.xyz = g_bEyeInstances[input.instanceIndex].specularTint;
#	else
	output.specTint.xyz = EmissiveColor_row0.xyz;
#	endif
#	if PIPBOY_SCREEN
		output.specTint.xyz += pipboySample * PipboyParams.w;
#	endif
#	if defined(FO4_TRUE_PBR)
		// FO4: float target; keep vanilla emission within its 8-bit range.
		output.specTint.xyz = saturate(output.specTint.xyz);
#	endif

#	if BLEND
		float blendAlpha = (AlphaScale_row0.y == 1.0) ? albedoSample.a : 1.0;
		clip(AlphaScale_row0.x * blendAlpha - (4.0 / 255.0));
		blendAlpha *= AlphaScale_row0.x;
		output.albedo.w = blendAlpha;
		output.normalOct.w = blendAlpha;
#		if SKIN_TINT
		output.auxA.w = 0.019608;
#		elif HAIR
#			if BLEND && GRADIENT_REMAP && ADDITIONAL_ALPHA_MASK
		output.auxA.w = blendAlpha;
#			else
		output.auxA.w = min(max(blendAlpha, 5.0 / 255.0), 1.0);
#			endif
#		elif SKEW_SPECULAR_ALPHA
		output.auxA.w = pow(blendAlpha, 0.1);
#		else
		output.auxA.w = blendAlpha;
#		endif
		output.specTint.w = blendAlpha;
#		if defined(FO4_WETNESS_DECAL)
		// FO4: authored values identify liquids, since wetness lowers their spec.
		float liquid = wet.water ? FO4Wetness::Liquid(auxRoughness * SpecularParam.x, materialSample.x * SpecularParam.y) : 0.0;
		FO4Wetness::Decal decal = FO4Wetness::ResolveDecal(matVal, liquid, output.auxA.xy, output.auxA.w, wet.filmFacing, input.position.xy);
		output.material.z = decal.strength;
		output.material.w *= decal.ownership;
		output.material.x = FO4Wetness::LiquidMask(liquid, wetInputs.vertexNormal, output.material.x);
#		endif
#	else
#		ifdef FO4_PREPASS_VERTEX_AO
	// 1 - vertexAO as upstream's Masks2; SSGI composite and Skylighting read it.
#			if GRASS && VC
	output.specTint.w = 1.0 - grassVertexAO;
#			elif VC && !LANDSCAPE && !HAIR && !EYE && !SKIN_TINT && !GRADIENT_REMAP
	// FO4: gradient remap reads COLOR0.x as a row index, not baked AO.
	// Albedo is already linear here, so unlike upstream the max needs no ColorToLinear.
	output.specTint.w = 1.0 - max(max(input.vertexColor.x, input.vertexColor.y), input.vertexColor.z);
#			else
	output.specTint.w = 0.0;
#			endif
#		endif
#		if HAIR
#			if GRADIENT_REMAP
	output.albedo.w = albedoSample.y;
#			else
	output.albedo.w = 0.0;
	FO4_HAIR_UNMASKED_STRAND(output.albedo.w);
#			endif
#		elif INSTANCED && !LANDSCAPE
	output.albedo.w = instanceRecord.rows[7].z;
#		elif EYE && COMBINED
	output.albedo.w = eyeScroll.z;
#		else
	output.albedo.w = SpecularParam.z;
#		endif
#	endif

#	if FACE && ADDITIONAL_ALPHA_MASK
		float faceInfluence = (1.0 - faceDetail.w) * input.faceMask;
		float faceAlbedoScale = faceInfluence * -0.3 + 1.0;
		float3 faceAlbedo = albedoSample.xyz * faceAlbedoScale;
#	endif

#	if LANDSCAPE
		bool landFadeApplies = (landFlags.w != -1.0);
		float alphaFade = saturate(1.0 - fadeScale);
#	elif EYE && COMBINED
	float eyeFadeFlag = g_bEyeInstances[input.instanceIndex].fadeFlag;
	bool eyeFadeApplies = (eyeFadeFlag != -1.0);
	float alphaFade = saturate(
		1.0 - wet.albedo * eyeFadeFlag);
#	elif !PIPBOY_SCREEN || !ADDITIONAL_ALPHA_MASK
	bool bypassFade = (WetnessControl_Spec.w == -1.0);
	float alphaFade = bypassFade ? 1.0 : (1.0 - fadeScale);
#	endif
// The cut cap swaps the composed colour, so its single fade is applied after the swap.
#	if EYE && DISMEMBERMENT
		alphaFade = 1.0;
#	endif

#	if BONE_TINTING
		float4 boneIndex = SAMPLE_MATERIAL(g_tBoneIndex, g_sBoneIndex, uv);
		float2 boneUv = float2(boneIndex.y, frac(cb2_bone_tint_params.x));
		float4 boneTint = g_tBoneTint.Sample(g_sBoneTint, boneUv);
		float3 boneContribution = boneTint.xyz * boneTint.w * boneIndex.w * input.boneTint.w * 4.0;
#	endif
#	if FACE && !ADDITIONAL_ALPHA_MASK
		float faceInfluence = (1.0 - faceDetail.w) * input.faceMask;
		float faceAlbedoScale = faceInfluence * -0.3 + 1.0;
#	endif
#	if EYE && COMBINED
#		if GRADIENT_REMAP
		float3 eyeAlbedo = gradientSample.xyz;
#		else
		float3 eyeAlbedo = albedoSample.xyz;
#		endif
		[branch] if (eyeFadeApplies)
		{
			output.albedo.xyz = eyeAlbedo * alphaFade;
		}
		else
		{
			output.albedo.xyz = eyeAlbedo;
		}
#	elif GRADIENT_REMAP && HAIR && BLEND && ADDITIONAL_ALPHA_MASK
	float4 finalAlbedo = 0.0;
	finalAlbedo.x = albedoSample.y * 1.8;
	finalAlbedo.xzw = gradientSample.xyzw * finalAlbedo.xxxx;
	float hairAlpha = max(blendAlpha, 5.0 / 255.0);
	output.auxA.w = min(hairAlpha, 1.0);
	bool lateBypassFade = (WetnessControl_Spec.w == -1.0);
	float lateAlphaFade = lateBypassFade ? 1.0 : (1.0 - fadeScale);
	output.albedo.xyz = finalAlbedo.xzw * lateAlphaFade;
#	elif GRADIENT_REMAP
#		if BONE_TINTING
	output.albedo.xyz = gradientSample.xyz * alphaFade + boneContribution;
#		else
	output.albedo.xyz = gradientSample.xyz * alphaFade;
#		endif
#	else
#		if HAIR && BLEND
	output.albedo.xyz = 0.0;
#		else
#			if LANDSCAPE
	output.albedo.xyz = landFadeApplies ? (landAlbedo * alphaFade) : landAlbedo;
#			elif BONE_TINTING && FACE && ADDITIONAL_ALPHA_MASK
	output.albedo.xyz = faceAlbedo * alphaFade + boneContribution;
#			elif BONE_TINTING && FACE
	output.albedo.xyz = albedoSample.xyz * faceAlbedoScale * alphaFade + boneContribution;
#			elif BONE_TINTING
	output.albedo.xyz = albedoSample.xyz * alphaFade + boneContribution;
#			elif FACE && ADDITIONAL_ALPHA_MASK
	output.albedo.xyz = faceAlbedo * alphaFade;
#			elif FACE
	output.albedo.xyz = albedoSample.xyz * faceAlbedoScale * alphaFade;
#			elif PIPBOY_SCREEN && !ADDITIONAL_ALPHA_MASK
	output.albedo.xyz = albedoSample.xyz * alphaFade + pipboySample * PipboyParams.z;
#			elif !PIPBOY_SCREEN
	output.albedo.xyz = albedoSample.xyz * alphaFade;
#			endif
#		endif
#	endif
// The cut cap is its own surface: it replaces the composed colour, then takes the fade.
#	if EYE && DISMEMBERMENT
		if (dismembered) {
			output.albedo.xyz = PresetAlbedo(SAMPLE_MATERIAL(g_tCutAlbedo, g_sCutAlbedo, input.cutCoord).xyz);
		}
#		if VC && BLEND
		else {
#			if GRADIENT_REMAP
			// This branch uses the base texture instead of the gradient.
			albedoSample.xyz = PresetAlbedo(albedoSample.xyz);
#			endif
			output.albedo.xyz = albedoSample.xyz * input.vertexColor.xyz;
		}
#		endif
		output.albedo.xyz *= (WetnessControl_Spec.w == -1.0) ? 1.0 : (1.0 - fadeScale);
#	endif
#	if defined(FO4_WETNESS)
		FO4_VANILLA_FILM
		{
			[branch] if (wet.water) output.albedo.xyz = FO4Wetness::WetAlbedo(output.albedo.xyz, wet.darkening, 1.0);
#		if !HAIR || BLEND
			// Without an envmap slot the composite adds no cube lobe back.
			output.albedo.xyz *= output.material.y > 0.5 / 255.0 ? 1.0 - wet.filmReflection : 1.0;
#		endif
		}
#	endif

#	if defined(GRASS_LIGHTING) && GRASS
		// FO4: every light multiplies these colors, so they carry the visibility.
		output.albedo.xyz *= canopyVisibility;
		output.auxA.y *= canopyVisibility;
#	endif
#	if !BLEND
#		if PIPBOY_SCREEN
		output.auxA.w = 0.0156864;
#		elif SKIN_TINT
		output.auxA.w = 0.019608;
#		elif HAIR
		output.auxA.w = 0.0039216;
#		elif FACE
		output.auxA.w = 0.019608;
#		else
		output.auxA.w = 1.0;
#		endif
#	endif
#	if defined(VANILLA_PBR) && EYE && !BLEND && !PIPBOY_SCREEN && !SKIN_TINT && !HAIR && !FACE
		// FO4: eyes share the default class; a spare class lets Vanilla PBR find them.
		output.auxA.w = 254.0 / 255.0;
#	endif

#	if PREPASS_MOTION_VECTOR
#		if TESSELLATE_DISP_HEIGHT
		float4 worldPosition = float4(input.curr_pos_u.xyz, 1.0);
		float currClipX = dot(UnjitteredWorldToClip_row0, worldPosition);
		float currClipY = dot(UnjitteredWorldToClip_row1, worldPosition);
		float currClipW = dot(UnjitteredWorldToClip_row3, worldPosition);
		float2 currNDC = float2(currClipX, currClipY) / currClipW.xx;

		float prevClipX = dot(PreviousWorldToClip_row0, worldPosition);
		float prevClipY = dot(PreviousWorldToClip_row1, worldPosition);
		float prevClipW = dot(PreviousWorldToClip_row3, worldPosition);
		float2 prevNDC = float2(prevClipX, prevClipY) / prevClipW.xx;
#		else
		float4 currWorld = float4(input.curr_pos_u.xyz, 1.0);
		float currClipX = dot(UnjitteredWorldToClip_row0, currWorld);
		float currClipY = dot(UnjitteredWorldToClip_row1, currWorld);
		float currClipW = dot(UnjitteredWorldToClip_row3, currWorld);
		float2 currNDC = float2(currClipX, currClipY) / currClipW.xx;

		float4 prevWorld = float4(input.prev_pos_v.xyz, 1.0);
		float prevClipX = dot(PreviousWorldToClip_row0, prevWorld);
		float prevClipY = dot(PreviousWorldToClip_row1, prevWorld);
		float prevClipW = dot(PreviousWorldToClip_row3, prevWorld);
		float2 prevNDC = float2(prevClipX, prevClipY) / prevClipW.xx;
#		endif

		output.motionVec = (currNDC - prevNDC) * float2(-0.5, 0.5);
#	endif
#	if defined(FO4_PREPASS_AUX)
	// Every draw writes all channels, so nothing keeps another surface's value.
#		if defined(EXTENDED_MATERIALS)
		const float auxParallaxShadow = parallaxShadow;
#		else
		const float auxParallaxShadow = 1.0;
#		endif
		float auxSurface = 0.0;
#		if defined(TERRAIN_BLENDING) && !LANDSCAPE
		const float3 contactNormal = mul((float3x3)ViewToWorld, normalize(float3(input.tangent.z, input.bitangent.z, input.normal.z)));
		const bool groundContact = (PrepassFeatureLane.x & PrepassLaneFlag::GroundContact) != 0;
		if (groundContact)
			auxSurface = GroundContact::EncodeMark(contactNormal.z);
#		endif
#		if defined(SUBSURFACE_SCATTERING) && !LANDSCAPE
		if ((PrepassFeatureLane.x & PrepassLaneFlag::HumanSkin) != 0)
			auxSurface = 1.0;
#		endif
#		if BLEND
		const float auxCoverage = output.albedo.w;
#		else
		// Opaque alpha is data: 0 says no record.
		const float auxCoverage = 0.0;
#		endif
		output.aux = float4(auxParallaxShadow, auxSurface, 1, auxCoverage);
#		if defined(TERRAIN_BLENDING) && !LANDSCAPE && !BLEND
		if (groundContact)
			output.aux.w = GroundContact::EncodeLean(contactNormal.xy);
#		endif
#		if defined(GRASS_LIGHTING) && GRASS && !BLEND
		output.aux.w = clumpCode;
#		endif
#	endif
#	if defined(FO4_PREPASS_RECORD)
		output.f0 = float4(0.04, 0.04, 0.04, auxCoverage);
#	endif
#	if defined(FO4_SKIN)
		FO4Skin::StoreMaterial(output.auxA, output.aux, output.f0);
#	endif
#	if defined(FO4_TRUE_PBR_BRANCH) || defined(FO4_TRUE_PBR_LANDSCAPE)
		[branch] if (pbrPixel)
		{
			const float3 encodedVertexColor =
#		if VC && !GRADIENT_REMAP  // The palette takes red as a row offset.
				input.encodedColor;
#		else
				1.0;
#		endif
#		if GRASS
			const float3 vertexColorWeight = TruePBRPrepass::GrassVertexTint(encodedVertexColor);
#		else
			const float3 vertexColorWeight = TruePBRPrepass::VertexColorWeight(encodedVertexColor);
#		endif
#		if LANDSCAPE
			TruePBRPrepass::Surface surface = TruePBRPrepass::Decode(pbrLandBase, pbrLandRmaos, vertexColorWeight);
			const float wetGloss = landSval.x;
			const bool nativeDarkens = landFadeApplies;
			const uint lobeFlags = 0;
#		else
			float4 pbrRmaos = TruePBRPrepass::ScaleRmaos(materialSample, pbrRow);
#			if !BLEND
			pbrRmaos.x *= TruePBRPrepass::BackFaceRoughnessScale(pbrRow, input.isFrontFace != 0);
#			endif
			TruePBRPrepass::Surface surface = TruePBRPrepass::Decode(pbrBaseSample, pbrRmaos, vertexColorWeight);
#			if !BLEND && !GRASS
			[branch] if ((pbrRow.flags & (TruePBRRecord::Foliage | TruePBRRecord::Tree)) != 0)
				surface.roughness = PBR::FilterFoliageRoughness(surface.roughness, pbrNormalDx, pbrNormalDy);
#			endif
			const float3 dryBaseColor = surface.baseColor;
			const float wetGloss = sval.x;
			const bool nativeDarkens = WetnessControl_Spec.w != -1.0;
			const uint lobeFlags = pbrRow.flags & TruePBRRecord::ShadedLobes;
#		endif
#		if !TREE_ANIM || GRASS  // Lighting.hlsl:902-904: animated trees stay dry.
			// Native wetness: relative gloss, and upstream's porosity darkening.
			const float dryGloss = svScrolls.x ? anchor.x * anchor.x : anchor.x;
			surface.roughness = TruePBRPrepass::WetRoughness(surface.roughness, wetGloss, dryGloss);
			float soaked = nativeDarkens ? saturate(wet.specular) * saturate(wet.specular) : 0.0;
#			if defined(FO4_WETNESS)
			soaked = max(soaked, wet.darkening);
			[branch] if (!pbrFilm)
			{
				// Metal's own lobe outshines the water, so its puddle mirrors less.
				wet.puddleCoverage *= lerp(1.0, FO4Wetness::FilmShare(wet, surface.roughness, surface.f0, surface.metallic), surface.metallic);
				float filmCoverage = FO4Wetness::FilmCoverage(wet, surface.roughness, surface.f0, surface.metallic);
#				if defined(FO4_TRUE_PBR_BRANCH)
				filmCoverage = pbrHair ? 0.0 : filmCoverage;
#					if !BLEND && !GRASS
				// Water lies on the coat, which takes the film below.
				if ((lobeFlags & TruePBRRecord::TwoLayer) != 0)
					filmCoverage *= 1.0 - saturate(pbrRow.coatStrength * pbrCoatSample.w);
#					endif
#				endif
				TruePBRPrepass::ApplyFilm(surface, filmCoverage, FO4Wetness::FilmF0);
			}
#			endif
			surface.baseColor = FO4Wetness::WetAlbedo(surface.baseColor, soaked, TruePBRPrepass::Porosity(surface.metallic, lobeFlags));
#		endif
#		if LANDSCAPE && LAND_LOD_BLEND
			// FO4: stock's LOD blend, toward a rough surface without specular.
			float3 pbrLodColor = landLodAlbedo * landColorNoise;
#			if VC
			pbrLodColor *= input.vertexColor.xyz;
#			endif
			surface.baseColor = lerp(surface.baseColor, pbrLodColor, input.lodBlend.z);
			surface.roughness = lerp(surface.roughness, 1.0, input.lodBlend.z);
			surface.f0 = lerp(surface.f0, 0.0, input.lodBlend.z);
#		endif

#		if defined(GRASS_LIGHTING) && GRASS
			surface.baseColor *= canopyVisibility;
			surface.f0 *= canopyVisibility;
#		endif
#		if BLEND
			const TruePBRPrepass::Blended blended = TruePBRPrepass::Blend(surface, output.albedo.w, screenNoise);
			output.albedo = blended.albedo;
			output.normalOct.w = blended.normalAlpha;
			output.auxA = blended.gloss;
#		else
			output.albedo = float4(surface.baseColor, 0.0);
			output.auxA = float4(1.0 - surface.roughness, 0.0, 0.0, TruePBRRecord::ClassTag / 255.0);
#			if defined(FO4_TRUE_PBR_BRANCH)
			if (pbrThin)
#				if GRASS
				output.auxA.w = TruePBRRecord::GrassClassTag / 255.0;
#				else
				output.auxA.w = TruePBRRecord::ThinClassTag / 255.0;
#				endif
			output.f0.w = TruePBRRecord::PackLobes(lobeFlags != 0 ? PrepassFeatureLane.y & 0xFFFF : 0, input.isFrontFace != 0);
#			endif
#		endif
			output.material = 0.0;
#		if !BLEND
			// The composite's Resolve reads the march, which a faint puddle skips.
			output.material.x = wet.puddleCoverage > 0.1 ? FO4GBufferViews::EncodePuddle(wet.puddleCoverage) : 0.0;
#		endif
			float3 emission = 0.0;
#		if defined(FO4_TRUE_PBR_BRANCH)
#			if GLOWMAP
			[branch] if ((pbrRow.flags & TruePBRRecord::HasEmissive) != 0)
#				if GRASS
				// RunGrass.hlsl:921-927: grass glow takes no emissive color.
				emission = TruePBRPrepass::Emission(glowMapSample.xyz, 1.0, 1.0, encodedVertexColor);
#				else
				emission = TruePBRPrepass::Emission(glowMapSample.xyz, EmissiveColor_row0.xyz, asfloat(PrepassFeatureLane.z), encodedVertexColor);
#				endif
#			else
			// Upstream decals emit white at scale 1 (TruePBR.cpp:1837-1877).
			[branch] if ((PrepassFeatureLane.w & PrepassLaneTexture::Emissive) != 0)
				emission = TruePBRPrepass::Emission(SAMPLE_MATERIAL(g_tPbrEmissive, g_sPbrEmissive, uv).xyz, 1.0, 1.0, encodedVertexColor);
#			endif
#		endif
			output.specTint.xyz = emission;
#		if defined(FO4_PREPASS_VERTEX_AO) && !BLEND
#			if GRASS
			output.specTint.w = 1.0 - TruePBRPrepass::GrassVertexAO(encodedVertexColor);
#			elif VC
			output.specTint.w = TruePBRPrepass::VertexOcclusion(encodedVertexColor);
#				if LANDSCAPE && defined(LOD_BLENDING)
			// Lighting.hlsl:3481-3484: the normalized color occludes nothing.
			if (FO4SharedData::EnabledLODBlending != 0)
				output.specTint.w = 0.0;
#				endif
#			else
			output.specTint.w = 0.0;
#			endif
#		endif
			output.aux.xyz = float3(auxParallaxShadow, auxSurface, surface.ao);
			output.f0.xyz = surface.f0;
#		if defined(FO4_TRUE_PBR_LANDSCAPE)
			// FO4: the id is the glint marker; the bytes hold the blended layers.
			[branch] if (pbrLandGlints)
			{
				TruePBRFeatureBytes::Samples features;
				features.features0 = 1.0;
				features.features1 = TruePBRGlint::Encode(TruePBRGlint::SelectCell(uint2(input.position.xy), geometricUv, pbrLandGlint), false, 0.0);
				TruePBRFeatureBytes::Pack(features, output.albedo, output.material, output.auxA, output.aux);
				output.f0.w = TruePBRRecord::PackId(TruePBRRecord::LandscapeGlintId, true);
			}
#		endif
#		if defined(FO4_WETNESS) && !BLEND
			[branch] if (pbrFilm)
			{
				TruePBRFeatureBytes::Pack(TruePBRFeatureBytes::EncodeFilm(wet.waterNormal, wet.filmGloss), output.albedo, output.material, output.auxA, output.aux);
				// A film has no use for this byte, so the mark stays.
				output.aux.y = auxSurface;
				output.f0.w = TruePBRRecord::PackId(pbrHair ? TruePBRRecord::HairFilmId : TruePBRRecord::FilmId, true);
			}
#		endif
#		if defined(FO4_TRUE_PBR_BRANCH) && !BLEND
			// Marschner hair has no feature samples; its bytes hold the film.
			[branch] if ((lobeFlags & ~TruePBRRecord::HairMarschner) != 0)
			{
				// Lighting.hlsl:2563-2566: this coat map ignores the march.
				const float2 featureUv = (lobeFlags & TruePBRRecord::InterlayerParallax) != 0 ? geometricUv : uv;
#			if GRASS
				// RunGrass.hlsl:705: the subsurface map skips the vertex color.
				const float3 featureVertexColor = 1.0;
#			else
				const float3 featureVertexColor = vertexColorWeight;
#			endif
				TruePBRFeatureBytes::Samples features = TruePBRFeatures::Sample(pbrRow, PrepassFeatureLane.w, featureUv, pbrCoatSample, featureVertexColor, dryBaseColor, surface.roughness);
#			if defined(GRASS_LIGHTING) && GRASS
				features.features0.xyz *= TransferFunctions::LinearToGamma22(canopyVisibility.xxx);
				// Grass reads no fuzz roughness map, so its byte is free.
				features.features1.z = 1.0 - clumpCode;
#			endif
				[branch] if (TruePBRDebug::IsFeatureView())
					TruePBRDebug::ApplyFeatures(features.features0.xyz, features.features1.xyz, output.albedo.xyz, output.specTint.xyz);
#			if defined(FO4_WETNESS) && !GRASS
				if ((lobeFlags & TruePBRRecord::TwoLayer) != 0)
					features.features1.w *= 1.0 - FO4Wetness::FilmCoverage(wet, pbrRow.coatRoughness * features.features1.w, pbrRow.coatSpecularLevel, 0.0);
#			endif
				TruePBRFeatures::Geometry featureGeometry = (TruePBRFeatures::Geometry)0;
				featureGeometry.normal = output.normalOct.xy;
#			if !MODELSPACENORMALS || SKINNED
				featureGeometry.frame = float3x3(tNorm, bNorm, nGeom) * (pbrFlip ? -1.0 : 1.0);
#			endif
#			if defined(EMAT_OBJECT)
				featureGeometry.interlayer = pbrRelief.interlayer;
				featureGeometry.entryNormal = mul(pbrRelief.entryNormal, viewToWorld);
#			endif
				featureGeometry.thin = pbrThin;
				featureGeometry.faceNormal = pbrFaceNormal;
				featureGeometry.pixel = uint2(input.position.xy);
				featureGeometry.uv = geometricUv;
				TruePBRFeatures::AddGeometry(features, pbrRow, PrepassFeatureLane.w, featureGeometry);
				TruePBRFeatureBytes::Pack(features, output.albedo, output.material, output.auxA, output.aux);
			}
#			if defined(TERRAIN_BLENDING)
			[branch] if (SharedData::terrainBlendingSettings.Enabled && lobeFlags != 0)
				TruePBRFeatureBytes::StoreGroundContact(output.aux, groundContact);
#			endif
#		endif
			[branch] if (TruePBRDebug::IsMaterialView())
				TruePBRDebug::ApplyMaterial(surface.baseColor, surface.roughness, surface.f0, surface.ao, output.albedo.xyz, output.specTint.xyz);
#		if defined(EMAT_OBJECT)
			[branch] if (TruePBRDebug::IsParallaxView())
				TruePBRDebug::ApplyParallax(uv - geometricUv, auxParallaxShadow, output.albedo.xyz, output.specTint.xyz);
#		endif
		}
#		if BLEND
		// A claimed draw that is not PBR keeps the class, normal and gloss beneath.
		else if ((PrepassFeatureLane.x & PrepassLaneFlag::BlendedClass) != 0)
		{
			output.normalOct.w = 0.0;
			output.auxA.w = 0.0;
		}
#		endif
#	endif
#	if defined(FO4_TRUE_PBR) && !LANDSCAPE && !defined(FO4_SKIN)
		// FO4: a landscape lane holds layer ids and a skin lane skin records.
		[branch] if (TruePBRDebug::IsRecordView() && PrepassFeatureLane.y != 0)
			TruePBRDebug::Apply(PrepassFeatureLane.y, output.albedo.xyz, output.specTint.xyz);
#	endif
#	if defined(FO4_TERRAIN_BLENDING)
		// The colour draw reads every blended target's alpha as the lerp factor.
		[branch] if (TerrainBlendingPass == 1)
		{
			output.albedo.w = terrainBlendFactor;
			output.normalOct.w = terrainBlendFactor;
#		if defined(FO4_PREPASS_RECORD)
			output.f0.w = terrainBlendFactor;
#		endif
		}
#	endif
		return output;
	}
#elif defined(BSDFPREPASS_VS_SOURCE)
// SPDX-License-Identifier: GPL-3.0-or-later WITH FO4-CS-Modding-Exception
// Exact AE 1.11.240 PrePass ordinary, tessellated, instanced, combined and terrain vertex cells.

// FO4: tree-wind grass writes its previous gust; stock reuses the current one.
#	if defined(MOTION_VECTOR_FIXES) && GRASS && VC && (TREE_ANIM || SPLINE)
#		define FO4_GRASS_PREVIOUS_GUST
#		define SPLINE_PREVIOUS_POSITION previousPosition
// FO4: bend at the previous length; the current one drops the radial gust.
#		define TREE_PREVIOUS_DISTANCE length(previousDelta)
#	else
#		define SPLINE_PREVIOUS_POSITION position
#		define TREE_PREVIOUS_DISTANCE treeDistance
#	endif

#	if defined(WETNESS_EFFECTS) && !TESSELLATE_DISP_HEIGHT
// FO4: skinned rain flow rides the bind pose, upstream's ModelPosition.
#		define FO4_WETNESS_MODEL_POSITION
#	endif

#	if defined(GRASS_COLLISION) && GRASS && VC
#		include "FO4/FO4ShaderData.hlsli"
#		include "GrassCollision/GrassCollision.hlsli"
#	endif

#	if defined(GRASS_WIND) && GRASS && VC && !SKINNED
#		define FO4_GRASS_WIND
#		define GRASS_WIND_REGISTER b3
#		include "FO4/FO4ShaderData.hlsli"
#		include "GrassCollision/GrassWind.hlsli"
#	endif

cbuffer PerFrame_CB12 : register(b12)
{
	float4 WorldToView_row0;
	float4 WorldToView_row1;
	float4 WorldToView_row2;
	float4 WorldToView_row3;
	row_major float4x4 ViewToClip;
	float4 WorldToClip_row0;
	float4 WorldToClip_row1;
	float4 WorldToClip_row2;
	float4 WorldToClip_row3;
	row_major float4x4 ViewToWorld;
	row_major float4x4 ClipToWorld;
	row_major float4x4 ClipToView;
	row_major float4x4 FirstPersonClipToView;
	float4 HairSpecularScaleAndPower;
	float4 HairSpecularShift;
	float4 WorldWetnessAndRainTransition;
	row_major float4x4 PreviousWorldToClip;
	float4 PosAdjust;
	float4 PreviousPosAdjust;
};

#	if LOD_LANDSCAPE || CLIP_VOLUME
cbuffer PerGeometry_CB0 : register(b0)
{
#		if LOD_LANDSCAPE
	// xy is the blend centre, zw the half extent that admits the drop.
	float4 HighDetailRange;
#		endif
#		if CLIP_VOLUME
	// The volume keeps its own rows, so a landscape call still owns the bounds row above it.
	float4 ClipVolume_row0;  // Clip-volume center.
	float4 ClipVolume_row1;  // Clip-volume extent.
#		endif
};
#	endif

cbuffer PerMaterial_CB1 : register(b1)
{
	float4 TexcoordOffset;  // Texcoord scale and bias.
};

#	if BONE_TINTING && SKINNED
// A skinned tint call rebinds the unused world rows as the palette's per-influence bit masks.
cbuffer PerCall_CB2 : register(b2)
{
	uint4 BoneTintIndices[4];
};
#	elif SKINNED && (GRASS || TREE_ANIM || SPLINE)
// A skinned wind call takes its transform from the palette, so its own rows start the buffer.
cbuffer PerCall_CB2 : register(b2)
{
#		if GRASS
	// xyz scales the blade against its instance lane.
	float4 ScaleMask_row0;
	// z starts the distance fade and w spans it.
	float4 ScaleMask_row1;
	float4 ScaleMask_row2;
#		endif
	// x aims the gust and z and w phase the previous and current wind.
#		if GRASS
	float4 ScaleMask_row3;
#			define WindVector ScaleMask_row3
#		else
	float4 WindVector;
#		endif
	// xy bound the gust and z is the wind clock.
#		if GRASS
	float4 ScaleMask_row4;
#			define WindVectorEx ScaleMask_row4
#		else
	float4 WindVectorEx;
#		endif
#		if GRASS
	// xy centre a collider, z weights its push and w is its radius.
	float4 ScaleMask_row5[4];
#			define ActorCollision ScaleMask_row5
#		endif
#		if TREE_ANIM || SPLINE
	// x is the span the sway measures against, z and w scale it.
	float4 TreeParams;
#		endif
};
#	else
cbuffer PerCall_CB2 : register(b2)
{
#		if SKINNED
	float4 DismemberHitLoc;
	float4 DismemberHitDir_row0;
	float4 DismemberHitDir_row1;
	float4 DismemberHitDir_row2;
	float4 DismemberHitDir_row3;
	float4 DismemberHitDir_row4;
	float4 cb2_idx6_previous_world_row2;
#		elif INSTANCED
	float4 World_row0;
	float4 World_row1;
	float4 World_row2;
	float4 World_row3;
	float4 World_row4;
	float4 World_row5;
	float4 World_row6;
#		else
	float4 World_row0;
	float4 World_row1;
	float4 World_row2;
	float4 World_row3;
	float4 PreviousWorld_row0;
	float4 PreviousWorld_row1;
	float4 PreviousWorld_row2;
#		endif
#		if LANDSCAPE || PIPBOY_SCREEN || MERGE_INSTANCED || TREE_ANIM || SPLINE || GRASS
#			if INSTANCED
	float4 World_row7;
#			else
	float4 PreviousWorld_row3;
#			endif
#		endif
#		if GRASS
	// xyz scales the blade against its instance lane.
	float4 ScaleMask_row0;
	// z starts the distance fade and w spans it.
#			if VC
	float4 AlphaParam_row0;
	float4 AlphaParam_row1;
#			else
	float4 ScaleMask_row1;
	float4 ScaleMask_row2;
#			endif
#		endif
#		if GRASS || TREE_ANIM || SPLINE
	// x aims the sway, y weights it, and z and w phase the previous and current wind.
#			if GRASS && !VC
	float4 ScaleMask_row3;
#				define WindVector ScaleMask_row3
#			else
	float4 WindVector;
#			endif
	// xy bound the sway amplitude and z is the wind clock.
#			if GRASS && !VC
	float4 ScaleMask_row4;
#				define WindVectorEx ScaleMask_row4
#			else
	float4 WindVectorEx;
#			endif
#		endif
#		if GRASS
	// xy centre a collider, z weights its push and w is its radius.
#			if VC
	float4 ActorCollision[4];
#			else
	float4 ScaleMask_row5[4];
#				define ActorCollision ScaleMask_row5
#			endif
#		endif
#		if TREE_ANIM || SPLINE
	// x is the span the sway measures against, z and w scale it.
	float4 TreeParams;
#		endif
#		if LANDSCAPE
	// A terrain call fades against the same rows it transforms with, so xy sheets and zw centres.
	float4 LandLODParamsVS;
#		endif
#		if PIPBOY_SCREEN
	float4 WorldView_row0;  // Screen projection.
	float4 WorldView_row1;
	float4 WorldView_row2;
#		endif
#		if MERGE_INSTANCED
	// z offsets the packed texcoord inside one merged vertex.
	uint4 VertexAttribOffsets1;
	// x strides a merged vertex, y counts an object's triangles and z is the first merged vertex.
	uint4 VertexAttribOffsets2;
#		endif
};

// A cut call rebinds the first two world rows as the cut plane's point and axis.
#		define CUT_POINT DismemberHitLoc
#		define CUT_AXIS DismemberHitDir_row0
#	endif

#	if SKINNED
cbuffer PerSkin_CB10 : register(b10)
{
	float4 cb10_bone_transform[180];
};

cbuffer PerSkin_CB9 : register(b9)
{
	float4 cb9_previous_bone_transform[180];
};
#	endif

// A structured terrain patch is a quad the instance indexes.
#	define STRUCTURED_TERRAIN (LANDSCAPE && INSTANCED)

// A terrain call spends its LOD axis on the patch fade, so only a non-terrain call drops height.
#	define LOD_HEIGHT_DROP (LOD_LANDSCAPE && !LANDSCAPE)

#	if defined(OG) && BLEND
// OG blends leave both frame lanes empty because they write no motion vector.
#		define MOTION_LANES 0
#	else
#		define MOTION_LANES 1
#	endif

#	if STRUCTURED_TERRAIN
cbuffer PerInstance_CB13 : register(b13)
{
	float4 cb13_terrain_quad[100];
};

struct TerrainQuad
{
	float pad0;
	float3 origin;
	float2 texcoord_offset;
	int variant;
	float4 pad1;
	float4 pad2;
	float4 pad3;
};

struct TerrainVertex
{
	float height;
	float3 color;
	float3 normal;
	float3 tangent;
	float3 binormal;
	float3 blend;
	float alpha;
};

StructuredBuffer<TerrainQuad> g_TerrainQuads : register(t4);
StructuredBuffer<TerrainVertex> g_TerrainVertices : register(t5);
#	elif INSTANCED
// Nine rows per instance: the world transform, five reserved rows and the texture scale-bias.
struct InstanceTransform
{
	float4 row0;
	float4 row1;
	float4 row2;
	float4 pad3;
	float4 pad4;
	float4 pad5;
	float4 texcoord_scale_bias;
	float4 pad7;
	float4 pad8;
};

cbuffer PerInstance_CB13 : register(b13)
{
	InstanceTransform cb13_instance[455];
};
#	endif

#	if COMBINED
struct CombinedTransform
{
	float4 row0;
	float4 row1;
	float4 row2;
	float4 previous_row0;
	float4 previous_row1;
	float4 previous_row2;
	float pad;
};

StructuredBuffer<CombinedTransform> g_CombinedTransforms : register(t6);
#	endif

#	if LOD_OBJECT_INSTANCED
// A LOD object instance places a model frame: xyz translates, w scales and the quaternion turns.
struct LodObjectTransform
{
	float4 translation_and_scale;
	float4 rotation;
};

StructuredBuffer<LodObjectTransform> g_LodObjectTransforms : register(t6);
StructuredBuffer<uint> g_LodObjectRemap : register(t7);
#	endif

#	if MERGE_INSTANCED
// A merged draw fetches its own vertices: t4 packs them, t6 and t7 index them, t8 places them.
ByteAddressBuffer g_MergedVertices : register(t4);
ByteAddressBuffer g_MergedIndices : register(t6);
ByteAddressBuffer g_MergedObjects : register(t7);

struct MergedTransform
{
	float4 row0;
	float4 row1;
	float4 row2;
	float4 row3;
	// x tints the merged vertex colour before it is linearised.
	float4 tint;
};

StructuredBuffer<MergedTransform> g_MergedTransforms : register(t8);

// A merged index list packs two entries per dword, so an odd entry takes the high half.
uint LoadMergedIndex(ByteAddressBuffer buffer, uint entry)
{
	uint odd = entry & 1;
	uint packed = buffer.Load(2 * entry - 2 * odd);
	return (packed & 0xFFFF) * (1 - odd) + (packed >> 16) * odd;
}

// The merged stream is half precision, so every dword it holds carries two lanes.
float2 UnpackHalf2(uint packed)
{
	return float2(f16tof32(packed), f16tof32(packed >> 16));
}

// A merged byte lane is unsigned; a direction lane doubles it back into a signed one.
float UnpackUnormByte(uint packed, uint shift)
{
	return ((packed >> shift) & 0xFF) / 255.0;
}

float4 UnpackUnorm4(uint packed)
{
	return float4(UnpackUnormByte(packed, 0), UnpackUnormByte(packed, 8),
		UnpackUnormByte(packed, 16), UnpackUnormByte(packed, 24));
}

float UnpackSignedByte(uint packed, uint shift)
{
	return UnpackUnormByte(packed, shift) * 2.0 - 1.0;
}

float3 UnpackSigned3(uint packed)
{
	return float3(UnpackSignedByte(packed, 0), UnpackSignedByte(packed, 8),
		UnpackSignedByte(packed, 16));
}

float4 LoadMergedPosition(uint address)
{
	uint2 packed = g_MergedVertices.Load2(address);
	return float4(UnpackHalf2(packed.x), UnpackHalf2(packed.y));
}
#	endif

// FO4: a contact draw's first cell covers the screen; the rest collapse.
#	if defined(TERRAIN_BLENDING) && LANDSCAPE && !STRUCTURED_TERRAIN && !TESSELLATE_DISP_HEIGHT
#		define FO4_TERRAIN_BLENDING
#		include "TerrainBlending/GroundContact.hlsli"
// The quad's value in the contact mask; unbound reads 0, the land itself.
StructuredBuffer<float> TerrainBlendingMask : register(t101);
#	endif

// A merged draw feeds itself, so the pipeline hands it nothing but the vertex id.
#	define ATTRIBUTE_VERTEX (!MERGE_INSTANCED)

// A wind regime bends the model frame itself, so it brings the attributes that frame needs.
#	define WIND_FRAME (GRASS || SPLINE || TREE_ANIM)

struct VertexInput
{
#	if ATTRIBUTE_VERTEX
	float4 position: POSITION0;
#		if TEXTURE
	float2 texcoord: TEXCOORD0;
#		endif
#		if NORMALS || WIND_FRAME
	float4 normal: NORMAL0;
#		endif
#		if BINORMAL_TANGENT || WIND_FRAME
	float4 binormal: BINORMAL0;
#		endif
#		if VC || TREE_ANIM || SPLINE
	float4 color: COLOR0;
#		endif
#		if SKINNED
	float4 blend_weight: BLENDWEIGHT0;
	float4 blend_indices: BLENDINDICES0;
#		endif
#		if LANDSCAPE
	float4 terrain: TEXCOORD3;
#		endif
#		if EYE
	float eye_index: TEXCOORD2;
#		endif
#		if GRASS
	float4 grass_origin: TEXCOORD4;
	float4 grass_row0: TEXCOORD5;
	float4 grass_row1: TEXCOORD6;
	// x closes the instance basis; y drives the per-blade scale.
	float4 grass_row2: TEXCOORD7;
#		endif
#		if INSTANCED || LOD_OBJECT_INSTANCED
	uint instance_id: SV_InstanceID;
#		endif
#	endif
#	if STRUCTURED_TERRAIN || MERGE_INSTANCED || defined(FO4_TERRAIN_BLENDING)
	uint vertex_id: SV_VertexID;
#	endif
};

// An ablated attribute leaves the signature, so its consumers read a neutral constant instead.
#	if TEXTURE && ATTRIBUTE_VERTEX
#		define INPUT_TEXCOORD input.texcoord
#	else
#		define INPUT_TEXCOORD float2(0.0, 0.0)
#	endif

#	if (NORMALS || WIND_FRAME) && ATTRIBUTE_VERTEX
#		define INPUT_NORMAL input.normal
#	else
#		define INPUT_NORMAL float4(0.0, 0.0, 0.0, 0.0)
#	endif

#	if (BINORMAL_TANGENT || WIND_FRAME) && ATTRIBUTE_VERTEX
#		define INPUT_BINORMAL input.binormal
#	else
#		define INPUT_BINORMAL float4(0.0, 0.0, 0.0, 0.0)
#	endif

#	if EYE
#		define INPUT_EYE_INDEX input.eye_index
#	else
#		define INPUT_EYE_INDEX 0.0
#	endif

#	if INSTANCED
#		define INPUT_INSTANCE_ID input.instance_id
#	else
#		define INPUT_INSTANCE_ID 0
#	endif

// A merged draw carries its colour in its own stream; every other call reads the attribute.
#	if MERGE_INSTANCED
#		define VERTEX_COLOR mergedColor
#	else
#		define VERTEX_COLOR input.color
#	endif

#	if TESSELLATE_DISP_HEIGHT
struct VertexOutput
{
	float4 position: POSITION0;
	float3 normal: NORMAL0;
	float3 binormal: BINORMAL0;
	float3 tangent: TANGENT0;
	float2 texcoord: TEXCOORD0;
#		if EYE && DISMEMBERMENT
	float2 dismember: TEXCOORD7;
#		endif
#		if VC
	float4 color: COLOR0;
#		endif
	float4 position1: POSITION1;
	float4 position2: POSITION2;
};
#	else
struct VertexOutput
{
	float4 position: SV_POSITION;
	float3 tangentRow0: TEXCOORD0;
#		if FACE
	// The face lane packs into the spare component of the first tangent row.
	float eyeIndexSquare: TEXCOORD6;
#		endif
	float3 tangentRow1: TEXCOORD1;
	float3 tangentRow2: TEXCOORD2;
	float4 currentPositionAndU: TEXCOORD3;
	float4 previousPositionAndV: TEXCOORD4;
#		if defined(FO4_WETNESS_MODEL_POSITION)
	float3 wetModelPosition: TEXCOORD10;
#		endif
#		if VC
	float4 color: COLOR0;
#		endif
#		if defined(FO4_ENCODED_VERTEX_COLOR)
	float3 encodedColor: COLOR3;
#		endif
#		if defined(GRASS_LIGHTING) && GRASS
	float4 canopyPosition: TEXCOORD5;
	float3 canopyUp: TEXCOORD6;
#		endif
#		if BONE_TINTING
	float4 boneTint: COLOR1;
#		endif
#		if INSTANCED || COMBINED
	uint instanceIndex: COLOR2;
#		endif
#		if LOD_HEIGHT_DROP
	float2 blendCoord: TEXCOORD9;
#		endif
#		if DISMEMBERMENT_MEATCUFF
	float2 dismember: TEXCOORD6;
	float3 cuffRadial: TEXCOORD7;
	float3 cuffAxis: TEXCOORD8;
	float3 cuffNormal: TEXCOORD9;
#		endif
#		if LANDSCAPE
	float2 terrainTexcoord: TEXCOORD6;
	float4 terrainBlend: TEXCOORD7;
	float3 terrainFade: TEXCOORD8;
#		endif
#		if PIPBOY_SCREEN
	float3 screenPosition: TEXCOORD6;
#		endif
#		if CLIP_VOLUME
	float clipDistance: SV_ClipDistance;
#		endif
};
#	endif

// The native folds the frame offset lanes into the first three row translations.
float3 TransformPosition(float4 row0, float4 row1, float4 row2, float3 offset, float4 position)
{
	float3 translation = float3(row0.w - offset.x, row1.w - offset.y, row2.w - offset.z);
	return float3(
		dot(float4(row0.xyz, translation.x), position),
		dot(float4(row1.xyz, translation.y), position),
		dot(float4(row2.xyz, translation.z), position));
}

// A blade offsets both frames at once, so the second transform takes its rows already folded.
float3 TransformRows(float4 row0, float4 row1, float4 row2, float3 translation, float4 position)
{
	return float3(
		dot(float4(row0.xyz, translation.x), position),
		dot(float4(row1.xyz, translation.y), position),
		dot(float4(row2.xyz, translation.z), position));
}

#	if LANDSCAPE
// The terrain patch is axis aligned, so the transform above collapses to a two term axis dot.
float3 OffsetPosition(float4 position, float3 offset)
{
	return float3(
		dot(float2(1.0, 1.0), float2(position.x, -offset.x)),
		dot(float2(1.0, 1.0), float2(position.y, -offset.y)),
		dot(float2(1.0, 1.0), float2(position.z, -offset.z)));
}
#	endif

// Keep the cbuffer row first so fxc emits the native dp4 operand order.
float3 ConcatenateRow(float4 row, float4 column0, float4 column1, float4 column2)
{
	return float3(dot(row, column0), dot(row, column1), dot(row, column2));
}

float3 ConcatenateRow(float4 row, float3 column0, float3 column1, float3 column2)
{
	return float3(dot(row.xyz, column0), dot(row.xyz, column1), dot(row.xyz, column2));
}

// Keep the cbuffer row first so fxc emits the native dp4 operand order.
float3 ProjectRows(float4 row0, float4 row1, float4 row2, float4 position)
{
	return float3(dot(row0, position), dot(row1, position), dot(row2, position));
}

float3 ProjectRows(float3 row0, float3 row1, float3 row2, float3 direction)
{
	return float3(dot(row0, direction), dot(row1, direction), dot(row2, direction));
}

// A cleared texture attribute drops its scale-bias with it, so the lane leaves as a literal zero.
float2 ScaleTexcoord(float2 texcoord, float4 scaleBias)
{
#	if TEXTURE
	return texcoord * scaleBias.zw + scaleBias.xy;
#	else
	return float2(0.0, 0.0);
#	endif
}

// Keep the projected row first so fxc emits the native dp3 operand order.
float3 ProjectBasis(float3 row, float3 tangent, float3 binormal, float3 normal)
{
	return float3(dot(row, tangent), dot(row, binormal), dot(row, normal));
}

#	if MERGE_INSTANCED
// The merged object owns a 4x4 whose upper 3x3 turns a model direction into the merged frame.
float3 TurnMerged(MergedTransform transform, float3 direction)
{
	return ProjectBasis(direction,
		float3(transform.row0.x, transform.row1.x, transform.row2.x),
		float3(transform.row0.y, transform.row1.y, transform.row2.y),
		float3(transform.row0.z, transform.row1.z, transform.row2.z));
}

// The last row of that 4x4 translates the turned position and its w scales it.
float3 PlaceMerged(MergedTransform transform, float3 position)
{
	return transform.row3.w * TurnMerged(transform, position) + transform.row3.xyz;
}
#	endif

#	if LOD_OBJECT_INSTANCED
// Rodrigues on a unit quaternion: the doubled cross turns a model direction into instance space.
float3 RotateByQuaternion(float4 rotation, float3 direction)
{
	float3 turn = 2.0 * cross(rotation.xyz, direction);
	return direction + rotation.w * turn + cross(rotation.xyz, turn);
}
#	endif

#	if GRASS
// A blade leans on a gust whose shape folds a doubled sine into a cosine ripple.
float GrassWave(float angle)
{
	float phase;
	float ripple;
	sincos(angle, phase, ripple);
	float2 wave = sin(phase * float2(3.1415927, 6.2831853));
	return (wave.x + wave.y) * 0.3 + cos(ripple * 3.1415927) * 0.2 + 1.0;
}

float GrassGust(float angle, float halfSpan)
{
	return GrassWave(angle) * halfSpan + WindVectorEx.x;
}

// Each collider pushes the blade sideways in clip space only, so the world lane keeps its place.
float3 CollideGrass(float3 world, float contact)
{
	float2 pushed = world.xy;
	[loop] for (uint collider = 0; collider < 4; ++collider)
	{
		float4 sphere = ActorCollision[collider];
		float3 delta = float3(pushed, world.z) - float3(sphere.xy, sphere.w * 0.17 + world.z);
		float reach = length(delta);
		float bite = max(sphere.w - reach, 0.0);
		float fade = saturate(reach / (0.33 * sphere.w));
		float2 direction = normalize(delta).xy;
		float falloff = 1.0 - fade;
		pushed += contact * (direction * (bite * falloff)) * sphere.z;
	}
	return float3(pushed, world.z);
}
#	endif

#	if TREE_ANIM || SPLINE
// Half the sway band, shared by every gust the wind rows drive.
float WindHalfRange()
{
	return (WindVectorEx.y - WindVectorEx.x) * 0.5;
}
#	endif

#	if SPLINE
// The drift folds a slow beat of the instance seed into the gust before the throw.
float SplineDrift(float seed, float beat, float clock)
{
	return seed * sin(seed * beat) / clock;
}
#	endif

#	if TREE_ANIM
// A trunk leans with its height ratio, and the doubled sine shapes each gust.
float3 TreeThrow(float ratio, float seed, float wind)
{
	float2 gust;
#		if SKINNED
	// A skinned trunk brings no seed, so the gust folds the wind term ahead of the height lean.
	gust = sin(sin(seed + wind + ratio * -1.5) * float2(3.1415927, 6.2831853));
#		else
	gust = sin(sin(ratio * -1.5 + seed + wind) * float2(3.1415927, 6.2831853));
#		endif
	float3 swing = ((gust.x * 0.3 + gust.y + 2.0) * WindHalfRange() + WindVectorEx.x) * ratio;
	return swing / 3.0;
}

// The trunk keeps its length as it leans, so the bend renormalises the offset from its base.
float3 BendTree(float3 origin, float3 delta, float distance, float3 lean)
{
	return normalize(delta + lean) * distance + origin;
}
#	endif

#	if LANDSCAPE
// The fade measures the patch position, so it is taken before the frame offset.
float TerrainFade(float4 position)
{
	float2 delta = LandLODParamsVS.zw - float2(dot(World_row0, position), dot(World_row1, position));
	return 1.0 - saturate((9625.6 - length(delta)) / 2662.4);
}
#	endif

#	if SKINNED
// A palette entry is three rows; the native subtracts the frame offset from every row it blends.
float3x4 BoneMatrix(float4 row0, float4 row1, float4 row2, float3 offset)
{
	return float3x4(
		row0 - float4(0.0, 0.0, 0.0, offset.x),
		row1 - float4(0.0, 0.0, 0.0, offset.y),
		row2 - float4(0.0, 0.0, 0.0, offset.z));
}

float3x4 CurrentBone(int index, float3 offset)
{
	return BoneMatrix(cb10_bone_transform[index], cb10_bone_transform[index + 1],
		cb10_bone_transform[index + 2], offset);
}

float3x4 PreviousBone(int index, float3 offset)
{
	return BoneMatrix(cb9_previous_bone_transform[index], cb9_previous_bone_transform[index + 1],
		cb9_previous_bone_transform[index + 2], offset);
}

// Keep the frame vector first so fxc emits the native dp3 operand order.
float3 SkinDirection(float3 direction, float3x4 skin)
{
	return float3(dot(direction, skin[0].xyz), dot(direction, skin[1].xyz),
		dot(direction, skin[2].xyz));
}

float4 SkinPosition(float4 position, float3x4 skin)
{
	return float4(dot(position, skin[0]), dot(position, skin[1]), dot(position, skin[2]), 1.0);
}
#	endif

#	if BONE_TINTING && SKINNED
// A palette row admits an influence when the row owns its index group and holds its index bit.
float4 BoneTintRow(uint4 group, uint4 owner, uint4 bit, uint4 mask, float4 weight)
{
	return (group == owner) ? ((bit & mask) ? weight : 0.0) : 0.0;
}
#	endif

// A wind regime already spent the vertex alpha on its sway, so that lane leaves opaque.
#	if TREE_ANIM || SPLINE
#		define OUTPUT_ALPHA 1.0
#	else
#		define OUTPUT_ALPHA VERTEX_COLOR.a
#	endif

VertexOutput main(VertexInput input)
{
	VertexOutput output;

#	if STRUCTURED_TERRAIN
	int quadIndex = (int)cb13_terrain_quad[INPUT_INSTANCE_ID].x;
	int gridIndex = (int)input.vertex_id;
	int gridColumn = gridIndex % 17;
	int gridRow = (gridIndex - gridColumn) / 17;
	float2 gridCell = float2(gridColumn, gridRow);
	// Order is load-bearing: the scaled cell claims the first converted lane pair.
	float2 gridTexcoord = gridCell * 0.75;
	float2 gridLocal = gridCell * 128.0 - 2048.0;
	TerrainQuad quad = g_TerrainQuads[quadIndex];
	TerrainVertex corner = g_TerrainVertices[quadIndex * 289 + gridIndex];
	float4 position = float4(float3(gridLocal, corner.height) + quad.origin, 1.0);
	float fade = TerrainFade(position);
#	elif LOD_OBJECT_INSTANCED
	LodObjectTransform lodObject = g_LodObjectTransforms[g_LodObjectRemap[input.instance_id]];
	float4 position = float4(RotateByQuaternion(lodObject.rotation, input.position.xyz) * lodObject.translation_and_scale.w + lodObject.translation_and_scale.xyz, 1.0);
#	elif MERGE_INSTANCED
	uint mergedVertex = input.vertex_id + VertexAttribOffsets2.z;
	uint mergedAddress = LoadMergedIndex(g_MergedIndices, mergedVertex) * VertexAttribOffsets2.x;
	float4 mergedPosition = LoadMergedPosition(mergedAddress);
	uint mergedColorPacked = g_MergedVertices.Load(mergedAddress + VertexAttribOffsets1.w);
	float4 mergedColor = UnpackUnorm4(mergedColorPacked);
	// The object lookup only places the vertex, so it follows the stream the vertex came from.
	MergedTransform merged = g_MergedTransforms[LoadMergedIndex(g_MergedObjects,
		mergedVertex / (VertexAttribOffsets2.y * 3))];
	// An ablated direction axis drops the stream lane it reads, leaving a neutral packed word.
#		if NORMALS
	uint mergedNormalPacked = g_MergedVertices.Load(mergedAddress + VertexAttribOffsets1.x);
#		else
	uint mergedNormalPacked = 0;
#		endif
#		if BINORMAL_TANGENT
	uint mergedBinormalPacked = g_MergedVertices.Load(mergedAddress + VertexAttribOffsets1.y);
#		else
	uint mergedBinormalPacked = 0;
#		endif
	float2 mergedTexcoord =
		UnpackHalf2(g_MergedVertices.Load(mergedAddress + VertexAttribOffsets1.z));
	float4 position = float4(PlaceMerged(merged, mergedPosition.xyz), 1.0);
#	else
	float4 position = float4(input.position.xyz, 1.0);
#	endif
#	if defined(FO4_WETNESS_MODEL_POSITION)
	float3 wetModelPosition = position.xyz;
#	endif

#	if STRUCTURED_TERRAIN
	float3 normal = corner.normal;
	float3 binormal = corner.binormal;
	float3 tangent = corner.tangent;
#	elif MODELSPACENORMALS
	float3 normal = float3(0.0, 0.0, 1.0);
	float3 binormal = float3(0.0, 1.0, 0.0);
	float3 tangent = float3(1.0, 0.0, 0.0);
#	elif MERGE_INSTANCED
	float3 normal = TurnMerged(merged, UnpackSigned3(mergedNormalPacked));
	float3 binormal = TurnMerged(merged, UnpackSigned3(mergedBinormalPacked));
	float3 tangent = TurnMerged(merged, float3(mergedPosition.w,
											UnpackSignedByte(mergedNormalPacked, 24),
											UnpackSignedByte(mergedBinormalPacked, 24)));
#	elif GRASS
	// A blade unpacks its whole frame before it normalises, so the rows arrive together.
	float3 bladeNormal = INPUT_NORMAL.xyz * 2.0 - 1.0;
	float3 bladeBinormal = INPUT_BINORMAL.xyz * 2.0 - 1.0;
	float3 normal = normalize(bladeNormal);
	float3 binormal = normalize(bladeBinormal);
	float3 tangent = normalize(float3(input.position.w, INPUT_NORMAL.w * 2.0 - 1.0,
		INPUT_BINORMAL.w * 2.0 - 1.0));
#	else
	float3 normal = normalize(INPUT_NORMAL.xyz * 2.0 - 1.0);
	float3 binormal = normalize(INPUT_BINORMAL.xyz * 2.0 - 1.0);
	float3 tangent = normalize(float3(input.position.w, INPUT_NORMAL.w * 2.0 - 1.0,
		INPUT_BINORMAL.w * 2.0 - 1.0));
#	endif

// A blade owns its texture lane before it leans, so the scale-bias is taken with the basis.
#	define GRASS_TEXCOORD (GRASS && !INSTANCED && !MERGE_INSTANCED)

#	if GRASS_TEXCOORD
	float2 texcoord = ScaleTexcoord(INPUT_TEXCOORD, TexcoordOffset);
#	endif
#	if GRASS
	// The blade carries its own basis: two attribute rows and a third from their spare lanes.
	float3 grassRow2 = float3(input.grass_row2.x, input.grass_row0.w, input.grass_row1.w);
	float3 grassPlaced = ProjectRows(input.grass_row0.xyz, input.grass_row1.xyz, grassRow2,
		(input.grass_row2.y * ScaleMask_row0.xyz + 1.0) * input.position.xyz);
	normal = ProjectRows(input.grass_row0.xyz, input.grass_row1.xyz, grassRow2, normal);
	binormal = ProjectRows(input.grass_row0.xyz, input.grass_row1.xyz, grassRow2, binormal);
	tangent = ProjectRows(input.grass_row0.xyz, input.grass_row1.xyz, grassRow2, tangent);
#		if VC
	float2 grassAngle = float2(WindVector.w, WindVector.z) - (input.grass_origin.x + input.grass_origin.y) * 0.0078125;
	float grassSpan = (WindVectorEx.y - WindVectorEx.x) * 0.5;
	grassAngle *= WindVectorEx.z;
#			if defined(FO4_GRASS_WIND)
	float2 grassWaves = float2(GrassWave(grassAngle.x), GrassWave(grassAngle.y));
	float2 grassGusts = grassWaves * grassSpan + WindVectorEx.x;
	float grassSteadyLean = grassSpan + WindVectorEx.x;
	[branch] if (FO4SharedData::EnabledGrassWind != 0 && grassSteadyLean > 0.0)
	{
		float4 grassInstance = float4(input.grass_origin.xyz, 1.0);
		float2 grassWorld = float2(dot(World_row0, grassInstance), dot(World_row1, grassInstance));
		// FO4: the engine scales the whole angle, where upstream has a fixed 0.4.
		float grassFrequency = WindVectorEx.z / 0.4;
		float2 grassStorm = ApplyStormWaves(grassWaves - 1.0,
			input.grass_origin.xy * grassFrequency,
			WindVector.wz * grassFrequency * float2(FO4SharedData::GrassStormTime, FO4SharedData::GrassStormTimePrevious));
		// FO4: the wave is small beside a steady lean, so gusts use the lean's units.
		float2 grassWind = ApplyGrassGusts(grassStorm * (grassSpan / grassSteadyLean), grassWorld, grassWorld - PosAdjust.xy);
		grassGusts = (grassWind * FO4SharedData::GrassSwayScale + 1.0) * grassSteadyLean;
	}
#				define GRASS_GUST(frame) grassGusts.frame
#			else
#				define GRASS_GUST(frame) GrassGust(grassAngle.frame, grassSpan)
#			endif
	float grassSweep = GRASS_GUST(x) * (VERTEX_COLOR.a * VERTEX_COLOR.a * 0.5);
	float3 grassLean;
	sincos(WindVector.x, grassLean.y, grassLean.x);
	grassLean.z = 0.0;
	float3 grassGust = grassLean * grassSweep;
#		else
	float3 grassGust = float3(0.0, 0.0, 0.0);
#		endif
	normal = normalize(normal + grassGust);
	binormal = normalize(binormal + grassGust);
	tangent = normalize(tangent + grassGust);
	position.xyz = grassPlaced + grassGust + input.grass_origin.xyz;
#		if VC && (!(TREE_ANIM || SPLINE) || defined(FO4_GRASS_PREVIOUS_GUST))
	// The previous gust only shapes the previous frame, so it is taken after the blade lands.
	float3 grassPreviousGust = grassLean * (GRASS_GUST(y) * (VERTEX_COLOR.a * VERTEX_COLOR.a * 0.5));
#		elif !(TREE_ANIM || SPLINE)
	float3 grassPreviousGust = float3(0.0, 0.0, 0.0);
#		endif
#		if (TREE_ANIM || SPLINE) && !defined(FO4_GRASS_PREVIOUS_GUST)
	// A blade under another wind regime carries one gust, so both frames leave from it.
	float4 previousPosition = float4(position.xyz, 1.0);
#		else
	float4 previousPosition =
		float4(grassPlaced + (input.grass_origin.xyz + grassPreviousGust), 1.0);
#		endif
#		if VC
	// A blade tints with its instance lane, so the colour is taken where the blade lands.
	float3 grassColor = input.color.rgb * input.grass_origin.w;
#		endif
#	endif

#	if LOD_OBJECT_INSTANCED
	normal = RotateByQuaternion(lodObject.rotation, normal);
	binormal = RotateByQuaternion(lodObject.rotation, binormal);
	tangent = RotateByQuaternion(lodObject.rotation, tangent);
#	endif

#	if TREE_ANIM && !SKINNED
	// The trunk leans about both frame origins, so the two row translations land side by side.
	float3 treeOrigin = float3(World_row0.w - PosAdjust.x,
		World_row1.w - PosAdjust.y,
		World_row2.w - PosAdjust.z);
	float3 previousOrigin = float3(
		PreviousWorld_row0.w - PreviousPosAdjust.x,
		PreviousWorld_row1.w - PreviousPosAdjust.y,
		PreviousWorld_row2.w - PreviousPosAdjust.z);
#	endif

#	if TREE_ANIM
#		if GRASS
	// A blade already scales its own wind rows, so a grassy trunk takes the shape lane raw.
	float windStrength = TreeParams.w;
	float windClock = WindVectorEx.z * windStrength;
#		else
	// The trunk takes its strength and its leaf scale from one shape pair.
	float2 windScale = TreeParams.wz * float2(20.0, 0.035);
	float windStrength = windScale.x;
	float windClock = windStrength * WindVectorEx.z * 5.0;
#		endif
#		if SKINNED
	// A skinned trunk stands on the palette, not on a world row, so it seeds from the origin.
	float windSeed = 0.0;
#		else
	float windSeed = (World_row0.w - PosAdjust.x) + (World_row1.w - PosAdjust.y) + (World_row2.w - PosAdjust.z) + PosAdjust.x + PosAdjust.y + PosAdjust.z;
#		endif
	// The frame offset cancels out of the seed, so a tree keeps its phase as the origin moves.
	float windPhase = normal.x + normal.y + normal.z;
	windPhase = windPhase * 3.0 + windSeed;
	float2 windBeat = float2(WindVector.w, WindVector.z);
	float2 leafAngle = windBeat * windClock + windPhase;
#		if GRASS
	float leafScale = TreeParams.z * 0.035;
#		else
	float leafScale = windScale.y;
#		endif
	float2 leafGust = sin(leafAngle) * WindHalfRange() + WindVectorEx.x;
	float2 leafSway = leafGust * leafScale;
	float windWeight = saturate(VERTEX_COLOR.a);
#		if !GRASS && !SKINNED
	// A bare trunk keeps its previous frame where the leaf found it, so the sway lands later.
	float4 previousPosition = float4(position.xyz, 1.0);
#		endif
	position.xyz = normal * leafSway.x * windWeight + position.xyz;
#		if SKINNED
	// The palette blends an already bent vertex, so the trunk leans about the model origin.
	float treeRatio = (position.x + position.y + position.z) / TreeParams.x;
	float2 windTime = windBeat * WindVectorEx.z;
	float3 windLean;
	sincos(WindVector.x, windLean.y, windLean.x);
	windLean.z = 0.0;
	position.xyz = BendTree(float3(0.0, 0.0, 0.0), position.xyz, length(position.xyz),
		(TreeThrow(treeRatio, windSeed, windTime.x * windStrength) * windLean) * windWeight);
#		endif
#	endif

#	if INSTANCED && !LANDSCAPE
	InstanceTransform instance = cb13_instance[input.instance_id];
#	endif

#	if COMBINED
	uint transformIndex = (uint)INPUT_EYE_INDEX;
#		if !SKINNED
	CombinedTransform transform = g_CombinedTransforms[transformIndex];
#		endif
#	endif

#	if LOD_HEIGHT_DROP
// A skinned vertex has no single world row set, so its drop reads model space instead.
#		if SKINNED
	float3 blendPosition = position.xyz;
#		elif INSTANCED
	float3 blendPosition = TransformPosition(instance.row0, instance.row1, instance.row2,
		PosAdjust.xyz, position);
#		else
	float3 blendPosition = TransformPosition(World_row0, World_row1,
		World_row2, PosAdjust.xyz, position);
#		endif
	output.blendCoord = blendPosition.xy;
#		if !CLIP_VOLUME
	if (all(abs(blendPosition.xy - HighDetailRange.xy) < HighDetailRange.zw)) {
		// The near-zero height weight is the native's: it keeps the drop constant.
		position.z = position.z - (blendPosition.z * 0.000000001 + 230.0);
	}
#		endif
#	endif

#	if SPLINE && !TREE_ANIM
	// A spline sways both frames together, so the two swayed row translations land side by side.
	float3 splineOrigin = float3(World_row0.w - PosAdjust.x,
		World_row1.w - PosAdjust.y,
		World_row2.w - PosAdjust.z);
	float3 previousOrigin = float3(
		PreviousWorld_row0.w - PreviousPosAdjust.x,
		PreviousWorld_row1.w - PreviousPosAdjust.y,
		PreviousWorld_row2.w - PreviousPosAdjust.z);
	float splineRange = WindVectorEx.y - WindVectorEx.x;
	float2 splineBeat = float2(WindVector.w, WindVector.z) * 5.0;
	float splineSquare = splineRange * splineRange;
	float splineGust = splineSquare * 0.002;
	float3 splineClock = float3(WindVectorEx.z, WindVectorEx.z,
							 WindVectorEx.x) *
	                     float3(10.0, -40.0, 0.25);
	float splineSeed =
		dot(splineOrigin + PosAdjust.xyz, float3(1.0, 1.0, 1.0)) * 0.001;
	float splineDrift =
		SplineDrift(splineSeed, splineBeat.x, splineClock.x) * 3.1415927 + splineSeed;
	float splineWeight = WindVector.y * VERTEX_COLOR.a + 1.0;
	float splineAngle = splineWeight * splineDrift + splineClock.y;
	splineAngle = splineClock.x * splineBeat.x + splineAngle;
	float splineAmp = (splineGust * sin(splineAngle) + splineClock.z) * VERTEX_COLOR.a;
	float2 splineLean;
	sincos(WindVector.x, splineLean.y, splineLean.x);
	// Keep the lean packed and the translations scalar to preserve the native MAD allocation.
	float2 splineSway = splineLean * splineAmp;
	splineSway.x += splineOrigin.x;
	splineSway.y += splineOrigin.y;
	float previousSeed =
		dot(previousOrigin + PreviousPosAdjust.xyz, float3(1.0, 1.0, 1.0)) * 0.001;
	float previousDrift =
		SplineDrift(previousSeed, splineBeat.y, splineClock.x) * 3.1415927 + previousSeed;
	float previousAngle = splineWeight * previousDrift + splineClock.y;
	previousAngle = splineClock.x * splineBeat.x + previousAngle;
	float previousAmp = (splineGust * sin(previousAngle) + splineClock.z) * VERTEX_COLOR.a;
	float2 previousSway = splineLean * previousAmp;
	previousSway.x += previousOrigin.x;
	previousSway.y += previousOrigin.y;
#	endif

#	if GRASS && !SKINNED
	// The blade offsets both frames together, so the two row translations land side by side.
	float3 grassTranslation = float3(
		World_row0.w - PosAdjust.x,
		World_row1.w - PosAdjust.y,
		World_row2.w - PosAdjust.z);
	float3 grassPreviousTranslation = float3(
		PreviousWorld_row0.w - PreviousPosAdjust.x,
		PreviousWorld_row1.w - PreviousPosAdjust.y,
		PreviousWorld_row2.w - PreviousPosAdjust.z);
#	endif
#	if SKINNED
	float3 weights = input.blend_weight.xyz;
	float lastWeight = 1.0 - saturate(weights.x + weights.y + weights.z);
	int4 bone = (int4)(input.blend_indices * 765.01);
	float3x4 skin = weights.x * CurrentBone(bone.x, PosAdjust.xyz) + weights.y * CurrentBone(bone.y, PosAdjust.xyz) + weights.z * CurrentBone(bone.z, PosAdjust.xyz) + lastWeight * CurrentBone(bone.w, PosAdjust.xyz);
	float4 world = SkinPosition(position, skin);
#	elif TESSELLATE_DISP_HEIGHT
	float4 world = position;
#	elif STRUCTURED_TERRAIN
	float4 world = float4(OffsetPosition(position, PosAdjust.xyz), 1.0);
#	elif TREE_ANIM
	float4 worldRow0 = World_row0;
	float4 worldRow1 = World_row1;
	float4 worldRow2 = World_row2;
	float4 worldRow3 = World_row3;
	// The depth lane rides with the other three row dots, so it is taken before the bend.
	float3 treePlaced = TransformPosition(worldRow0, worldRow1, worldRow2,
		PosAdjust.xyz, position);
	float treeDepth = dot(worldRow3, position);
	float3 treeDelta = treePlaced - treeOrigin;
	float treeDistance = length(treeDelta);
	float treeRatio = (treeDelta.x + treeDelta.y + treeDelta.z) / TreeParams.x;
	float2 windTime = windBeat * WindVectorEx.z;
	// The flat lane keeps the lean a triple, so the sway never leaves the ground plane.
	float3 windLean;
	sincos(WindVector.x, windLean.y, windLean.x);
	windLean.z = 0.0;
	float4 world = float4(BendTree(treeOrigin, treeDelta, treeDistance,
							  (TreeThrow(treeRatio, windSeed, windTime.x * windStrength) * windLean) * windWeight),
		treeDepth);
#	elif SPLINE
	float4 worldRow0 = World_row0;
	float4 worldRow1 = World_row1;
	float4 worldRow2 = World_row2;
	float4 worldRow3 = World_row3;
	float4 world = float4(ProjectRows(
							  float4(worldRow0.xyz, splineSway.x),
							  float4(worldRow1.xyz, splineSway.y),
							  float4(worldRow2.xyz, splineOrigin.z), position),
		dot(worldRow3, position));
#	elif INSTANCED
	float4 worldRow0 = instance.row0;
	float4 worldRow1 = instance.row1;
	float4 worldRow2 = instance.row2;
	float4 world = float4(TransformPosition(worldRow0, worldRow1, worldRow2,
							  PosAdjust.xyz, position),
		1.0);
#	elif COMBINED
	float4 worldRow0 = transform.row0;
	float4 worldRow1 = transform.row1;
	float4 worldRow2 = transform.row2;
	float4 world = float4(TransformPosition(worldRow0, worldRow1, worldRow2,
							  PosAdjust.xyz, position),
		1.0);
#	elif GRASS
	float4 worldRow0 = World_row0;
	float4 worldRow1 = World_row1;
	float4 worldRow2 = World_row2;
	float4 worldRow3 = World_row3;
	float4 world = float4(TransformRows(worldRow0, worldRow1, worldRow2,
							  grassTranslation, position),
		dot(worldRow3, position));
#	else
	float4 worldRow0 = World_row0;
	float4 worldRow1 = World_row1;
	float4 worldRow2 = World_row2;
	float4 worldRow3 = World_row3;
	float4 world = float4(TransformPosition(worldRow0, worldRow1, worldRow2,
							  PosAdjust.xyz, position),
		dot(worldRow3, position));
#	endif

#	if SKINNED
	float3x4 previousSkin = weights.x * PreviousBone(bone.x, PreviousPosAdjust.xyz) + weights.y * PreviousBone(bone.y, PreviousPosAdjust.xyz) + weights.z * PreviousBone(bone.z, PreviousPosAdjust.xyz) + lastWeight * PreviousBone(bone.w, PreviousPosAdjust.xyz);
	float3 previous = SkinPosition(position, previousSkin).xyz;
#	elif TESSELLATE_DISP_HEIGHT
	float3 previous = position.xyz;
#	elif STRUCTURED_TERRAIN
	float3 previous = OffsetPosition(position, PreviousPosAdjust.xyz);
#	elif TREE_ANIM
	// The previous frame sways only where it is projected, so the leaf lane is taken here.
	previousPosition.xyz = normal * leafSway.y * windWeight + previousPosition.xyz;
	float3 previousDelta = TransformPosition(PreviousWorld_row0,
							   PreviousWorld_row1, PreviousWorld_row2,
							   PreviousPosAdjust.xyz, previousPosition) -
	                       previousOrigin;
	float previousRatio =
		(previousDelta.x + previousDelta.y + previousDelta.z) / TreeParams.x;
	float3 previous = BendTree(previousOrigin, previousDelta, TREE_PREVIOUS_DISTANCE,
		(windLean * TreeThrow(previousRatio, windSeed, windTime.y * windStrength)) * windWeight);
#	elif SPLINE
	float3 previous = ProjectRows(
		float4(PreviousWorld_row0.xyz, previousSway.x),
		float4(PreviousWorld_row1.xyz, previousSway.y),
		float4(PreviousWorld_row2.xyz, previousOrigin.z), SPLINE_PREVIOUS_POSITION);
#	elif GRASS
	float3 previous = TransformRows(PreviousWorld_row0,
		PreviousWorld_row1, PreviousWorld_row2,
		grassPreviousTranslation, previousPosition);
#	elif INSTANCED
	float3 previous = TransformPosition(worldRow0, worldRow1, worldRow2,
		PreviousPosAdjust.xyz, position);
#	elif COMBINED
	float3 previous = TransformPosition(transform.previous_row0, transform.previous_row1,
		transform.previous_row2, PreviousPosAdjust.xyz, position);
#	else
	float3 previous = TransformPosition(PreviousWorld_row0,
		PreviousWorld_row1, PreviousWorld_row2,
		PreviousPosAdjust.xyz, position);
#	endif

#	if SKINNED
	float3 worldNormal = normalize(SkinDirection(normal, skin));
	float3 worldBinormal = normalize(SkinDirection(binormal, skin));
	float3 worldTangent = normalize(SkinDirection(tangent, skin));
#	elif TESSELLATE_DISP_HEIGHT
	float3 worldNormal = normal;
	float3 worldBinormal = binormal;
	float3 worldTangent = tangent;
#	elif STRUCTURED_TERRAIN
	float3 column0 = float3(1.0, 0.0, 0.0);
	float3 column1 = float3(0.0, 1.0, 0.0);
	float3 column2 = float3(0.0, 0.0, 1.0);
#	elif INSTANCED || COMBINED
	float3 column0 = float3(worldRow0.x, worldRow1.x, worldRow2.x);
	float3 column1 = float3(worldRow0.y, worldRow1.y, worldRow2.y);
	float3 column2 = float3(worldRow0.z, worldRow1.z, worldRow2.z);
#	else
	float4 column0 = float4(worldRow0.x, worldRow1.x, worldRow2.x, worldRow3.x);
	float4 column1 = float4(worldRow0.y, worldRow1.y, worldRow2.y, worldRow3.y);
	float4 column2 = float4(worldRow0.z, worldRow1.z, worldRow2.z, worldRow3.z);
#	endif

#	if TESSELLATE_DISP_HEIGHT
	output.position = world;
	output.normal = worldNormal;
	output.binormal = worldBinormal;
	output.tangent = worldTangent;
#		if EYE && DISMEMBERMENT
	output.dismember = float2(input.eye_index * CUT_AXIS.w, 0.0);
#		endif
	output.texcoord = ScaleTexcoord(INPUT_TEXCOORD, TexcoordOffset);
#		if VC
	output.color = float4(pow(input.color.rgb, 2.2), input.color.a);
#		endif
	output.position1 = world;
	output.position2 = float4(previous, 1.0);
#	else
#		if GRASS && VC && defined(GRASS_COLLISION)
	float4 projected = world;
	// FO4: the contact field replaces the engine's four colliders, never both.
	[branch] if (FO4SharedData::EnabledGrassCollision != 0)
	{
		float3 grassRest = TransformRows(World_row0, World_row1, World_row2, grassTranslation,
			float4(grassPlaced + input.grass_origin.xyz, 1.0));
		float3 grassCenter = TransformRows(World_row0, World_row1, World_row2, grassTranslation,
			float4(input.grass_origin.xyz, 1.0));
		// FO4: instances are 90-unit patches; bend about each vertex's ground.
		grassCenter.xy = grassRest.xy;
		float3 grassDisplacement, grassPreviousDisplacement;
		// FO4: the spring recovery threw blades past upright toward the actor.
		GrassCollision::GetDisplacedPosition(grassRest, grassCenter, saturate(VERTEX_COLOR.a * 10.0),
			smoothstep(2048.0, 0.0, length(grassRest)), true, 0.75, grassDisplacement, grassPreviousDisplacement);
		// FO4: the bend moves the world and motion lanes, not only clip space.
		world.xyz += grassDisplacement;
		previous += grassPreviousDisplacement;
		projected = world;
	}
	else
	{
		projected.xyz = CollideGrass(world.xyz, saturate(ceil(VERTEX_COLOR.a)));
	}
#		elif GRASS && VC
	// The colliders only push the blade in clip space, so the world lane keeps its own place.
	float4 projected =
		float4(CollideGrass(world.xyz, saturate(ceil(VERTEX_COLOR.a))), world.w);
#		else
	float4 projected = world;
#		endif
	output.position.x = dot(WorldToClip_row0, projected);
	output.position.y = dot(WorldToClip_row1, projected);
	output.position.z = dot(WorldToClip_row2, projected);
	output.position.w = dot(WorldToClip_row3, projected);
#		if GRASS && VC
	// A blade fades out with distance, so its alpha lane carries the fade instead.
	output.color = float4(pow(grassColor, 2.2),
		1.0 - saturate((length(projected.xyz) - AlphaParam_row0.z) / AlphaParam_row0.w));
#			if defined(GRASS_OPTIMIZATIONS)
	// FO4: the cull stores thinning and edge fade in a lane the engine zeroes.
	output.color.a *= 1.0 - input.grass_row2.z;
#			endif
#			if defined(FO4_ENCODED_VERTEX_COLOR)
	output.encodedColor = grassColor;
#			endif
#		endif
#		if MOTION_LANES
	output.currentPositionAndU.xyz = world.xyz;
#		else
	output.currentPositionAndU.xyz = float3(0.0, 0.0, 0.0);
#		endif
#		if CLIP_VOLUME
	output.clipDistance =
		length((world.xyz - ClipVolume_row0.xyz) / ClipVolume_row1.xyz) - 1.0;
#		endif
#		if FACE
	output.eyeIndexSquare = INPUT_EYE_INDEX * INPUT_EYE_INDEX;
#		endif
#		if defined(FO4_WETNESS_MODEL_POSITION)
	output.wetModelPosition = wetModelPosition;
#		endif
#		if SKINNED
	output.tangentRow0 = ProjectBasis(WorldToView_row0.xyz, worldTangent, worldBinormal,
		worldNormal);
	output.tangentRow1 = ProjectBasis(WorldToView_row1.xyz, worldTangent, worldBinormal,
		worldNormal);
	output.tangentRow2 = ProjectBasis(WorldToView_row2.xyz, worldTangent, worldBinormal,
		worldNormal);
#		else
	float3 viewRow0 = ConcatenateRow(WorldToView_row0, column0, column1, column2);
	float3 viewRow1 = ConcatenateRow(WorldToView_row1, column0, column1, column2);
	float3 viewRow2 = ConcatenateRow(WorldToView_row2, column0, column1, column2);
	output.tangentRow0 = ProjectBasis(viewRow0, tangent, binormal, normal);
	output.tangentRow1 = ProjectBasis(viewRow1, tangent, binormal, normal);
	output.tangentRow2 = ProjectBasis(viewRow2, tangent, binormal, normal);
#		endif
#		if defined(GRASS_LIGHTING) && GRASS
	const float3 canopyPosition = ProjectRows(input.grass_row0.xyz, input.grass_row1.xyz, grassRow2, input.position.xyz);
	const float3 canopyUp = float3(input.grass_row0.z, input.grass_row1.z, grassRow2.z);
#			if SKINNED
	output.canopyPosition = float4(mul((float3x3)float3x4(WorldToView_row0, WorldToView_row1, WorldToView_row2), SkinDirection(canopyPosition, skin)), input.position.z);
	output.canopyUp = mul((float3x3)float3x4(WorldToView_row0, WorldToView_row1, WorldToView_row2), SkinDirection(canopyUp, skin));
#			else
	output.canopyPosition = float4(ProjectRows(viewRow0, viewRow1, viewRow2, canopyPosition), input.position.z);
	output.canopyUp = ProjectRows(viewRow0, viewRow1, viewRow2, canopyUp);
#			endif
#		endif
#		if STRUCTURED_TERRAIN
	float2 texcoord = gridTexcoord;
#		elif MERGE_INSTANCED
	float2 texcoord = ScaleTexcoord(mergedTexcoord, TexcoordOffset);
#		elif INSTANCED
	float2 texcoord = ScaleTexcoord(INPUT_TEXCOORD, instance.texcoord_scale_bias);
#		elif !GRASS_TEXCOORD
	float2 texcoord = ScaleTexcoord(INPUT_TEXCOORD, TexcoordOffset);
#		endif
	output.currentPositionAndU.w = texcoord.x;
	output.previousPositionAndV.w = texcoord.y;
#		if MOTION_LANES
	output.previousPositionAndV.xyz = previous;
#		else
	output.previousPositionAndV.xyz = float3(0.0, 0.0, 0.0);
#		endif
#		if STRUCTURED_TERRAIN
#			if VC
	output.color = float4(pow(corner.color, 2.2), 1.0);
#			endif
#			if INSTANCED || COMBINED
	output.instanceIndex = quadIndex;
#			endif
#		else
// A blade already wrote its faded colour with the clip position.
#			if VC && !GRASS
#				if MERGE_INSTANCED
	float3 encodedColor = merged.tint.x * mergedColor.rgb;
#				else
	float3 encodedColor = input.color.rgb;
#				endif
	output.color = float4(pow(encodedColor, 2.2), OUTPUT_ALPHA);
#				if defined(FO4_ENCODED_VERTEX_COLOR)
	output.encodedColor = encodedColor;
#				endif
#			endif
#			if BONE_TINTING
#				if SKINNED
	uint4 tintIndex = (uint4)(input.blend_indices * 255.01);
	uint4 tintBit = 1u << tintIndex;
	uint4 tintGroup = tintIndex & 96;
	float4 tintLane =
		BoneTintRow(tintGroup, 0, tintBit, BoneTintIndices[0], input.blend_weight) + BoneTintRow(tintGroup, 32, tintBit, BoneTintIndices[1], input.blend_weight) + BoneTintRow(tintGroup, 64, tintBit, BoneTintIndices[2], input.blend_weight) + BoneTintRow(tintGroup, 96, tintBit, BoneTintIndices[3], input.blend_weight);
	float tintWeight = tintLane.x + tintLane.y + tintLane.z + tintLane.w;
#				else
	float tintWeight = 1.0;
#				endif
	output.boneTint = float4(1.0, 1.0, 1.0, tintWeight);
#			endif
#			if DISMEMBERMENT_MEATCUFF
	float cutDepth = INPUT_EYE_INDEX * CUT_AXIS.w;
	output.dismember = float2(cutDepth, 0.0);
#				if MODELSPACENORMALS
	// The cuff frame is model space, so only a model-space cell resolves the cut plane.
	float3 cutOrigin = CUT_POINT.xyz + CUT_AXIS.xyz * -cutDepth;
	float3 cuffRadial = normalize(input.position.xyz - cutOrigin);
	float3 cuffAxis = normalize(CUT_AXIS.xyz - cutOrigin);
#				elif SKINNED
	float3 cuffRadial = worldNormal;
	float3 cuffAxis = float3(0.0, 0.0, 0.0);
#				else
	float3 cuffRadial = normal;
	float3 cuffAxis = float3(0.0, 0.0, 0.0);
#				endif
	output.cuffRadial = cuffRadial;
	output.cuffAxis = cuffAxis;
	output.cuffNormal = cross(cuffRadial, cuffAxis);
#			endif
#			if INSTANCED
	output.instanceIndex = input.instance_id;
#			elif COMBINED
	output.instanceIndex = transformIndex;
#			endif
#			if PIPBOY_SCREEN
	output.screenPosition = ProjectRows(WorldView_row0, WorldView_row1,
		WorldView_row2, position);
#			endif
#		endif
#		if LANDSCAPE
#			if STRUCTURED_TERRAIN
	float2 terrainOffset = quad.texcoord_offset;
#			else
	float2 terrainOffset = LandLODParamsVS.xy;
#			endif
	float2 terrainTexcoord = INPUT_TEXCOORD * (1.0 / 48.0) + terrainOffset;
	output.terrainTexcoord = float2(terrainTexcoord.x, 1.0 - terrainTexcoord.y);
#			if STRUCTURED_TERRAIN
	output.terrainBlend = float4(corner.blend, corner.alpha);
	output.terrainFade = float3(world.xy, quad.variant == -1 ? 0.0 : fade);
#			else
	output.terrainBlend = input.terrain;
#				if LOD_LANDSCAPE
	output.terrainFade = float3(world.xy, TerrainFade(position));
#				else
	output.terrainFade = float3(world.xy, 0.0);
#				endif
#			endif
#		endif
#	endif
#	if defined(FO4_TERRAIN_BLENDING)
	const float contactMask = TerrainBlendingMask[0];
	[branch] if (contactMask != 0.0)
	{
		const float2 grid = float2(input.vertex_id % ContactLayout::Side, input.vertex_id / ContactLayout::Side);
		output.position = float4(min(grid, 1.0) * 2.0 - 1.0, contactMask, 1.0);
		output.currentPositionAndU.xyz -= float3(grid * ContactLayout::CellSize, input.position.z);
	}
#	endif
	return output;
}
#else
#	error "Select one shader family stage or kernel."
#endif
