#ifndef FO4_TRUE_PBR_FORWARD_HLSLI
#define FO4_TRUE_PBR_FORWARD_HLSLI

// The includer declares the forward lighting family's PSInput and constants.
#if defined(TREE_ANIM)
// FO4: the adapter knows no tree permutation, as in the deferred stages.
#	undef TREE_ANIM
#	include "FO4/TruePBR/Lighting.hlsli"
#	define TREE_ANIM 1
#else
#	include "FO4/TruePBR/Lighting.hlsli"
#endif
#include "FO4/LinearSampler.hlsli"
#include "FO4/PrepassLane.h"
#ifdef DYNAMIC_CUBEMAPS
#	include "FO4/DynamicCubemaps/Composite.hlsli"
#endif

// FO4: the adapter put upstream's PBR namespace inside FO4TruePBR.
namespace FO4TruePBR
{
#include "FO4/TruePBR/Prepass.hlsli"
}
#include "FO4/TruePBR/Features.hlsli"

#if defined(EXTENDED_MATERIALS) && !MODELSPACENORMALS
#	define EMAT
#	define EMAT_OBJECT
#	define FO4_TRUE_PBR_PARALLAX
#	include "Common/Random.hlsli"
// FO4: the host binds the draw's slice alone at t24.
namespace Permutation
{
	static const uint4 HeightPyramidSlices = 0;
}
#	include "ExtendedMaterials/ExtendedMaterials.hlsli"
#	include "FO4/ObjectParallax.hlsli"
#	include "FO4/TruePBR/Parallax.hlsli"
#endif

// FO4: the decal emissive map; other materials use the engine's glow map.
Texture2D<float4> g_tPbrEmissive : register(t85);

// FO4: forward draws have no prepass lane.
cbuffer TruePBRForwardDraw : register(b11)
{
	uint4 ForwardLane;
	float4 LightingToWorld[3];
};

namespace TruePBRForward
{
	struct Draw
	{
		bool active;
		bool backFace;
		bool flip;
		TruePBRRecord::Row row;
		float2 uv;
		float4 coatSample;
		float parallaxShadow;
		bool interlayer;
		float3 entryNormal;
		float3 faceNormal;
		// Rows hold one axis of the lighting space each, flipped on back faces.
		float3x3 frame;
	};

	// Everything the native samples depend on; the lighting space is the VS's.
	Draw Begin(PSInput a_input, float3 a_viewDirection)
	{
		Draw draw = (Draw)0;
		draw.uv = a_input.texCoord;
		draw.coatSample = 1.0;
		draw.parallaxShadow = 1.0;
		draw.backFace = !a_input.isFrontFace;
		draw.faceNormal = FO4TruePBR::PBR::GetThinSurfaceFaceNormal(a_input.worldPosition.xyz, a_viewDirection, a_viewDirection);
		[branch] if (FO4SharedData::EnabledTruePBR != 0 && ForwardLane.y != 0)
			draw.row = TruePBRRecord::Records[ForwardLane.y & TruePBRRecord::IdMask];
		draw.active = (draw.row.flags & TruePBRRecord::Valid) != 0;
		// Lighting.hlsl:1379-1403: the normalized fade flips at half its range.
		draw.flip = draw.backFace && ((draw.row.flags & TruePBRRecord::ThinNormals) != 0 || a_input.worldPosition.w < 5120.0);
#if !MODELSPACENORMALS
		draw.frame = float3x3(a_input.tangentX, a_input.tangentY, a_input.tangentZ) * (draw.flip ? -1.0 : 1.0);
#endif
		[branch] if (draw.active && (draw.row.flags & TruePBRRecord::TwoLayer) != 0 && (ForwardLane.w & PrepassLaneTexture::Features0) != 0)
			draw.coatSample = SAMPLE_MATERIAL(g_tPbrFeatures0, g_sPbrFeatures0, a_input.texCoord);
#if defined(EMAT_OBJECT)
		float3x3 tbnTr = transpose(draw.frame);
		tbnTr[0] = normalize(tbnTr[0]);
		tbnTr[1] = normalize(tbnTr[1]);
		tbnTr[2] = normalize(tbnTr[2]);
		const bool marches = draw.active && SharedData::extendedMaterialSettings.EnableParallax && (ForwardLane.w & PrepassLaneTexture::Displacement) != 0;
		const DisplacementParams displacement = FO4Parallax::ObjectParams(a_input.worldPosition.xyz, tbnTr[2], a_viewDirection, marches);
		[branch] if (marches)
		{
			const float noise = Random::InterleavedGradientNoise(a_input.position.xy, SharedData::FrameCount);
			const TruePBRParallax::Relief relief = TruePBRParallax::Trace(draw.row, ForwardLane.w, draw.coatSample.w, a_input.texCoord, a_input.worldPosition.w, a_viewDirection, geometryData[0].xyz, tbnTr,
				noise, normalTexture, normalSampler, displacement, false, (StochasticOffsets)0);
			draw.uv = relief.uv;
			draw.parallaxShadow = relief.shadow;
			draw.interlayer = relief.interlayer;
			draw.entryNormal = relief.entryNormal;
		}
#endif
		return draw;
	}

	// a_viewSpace is any view basis: the stored normals and lobes only need one.
	FO4TruePBR::Surface MakeSurface(Draw a_draw, PSInput a_input, float3x3 a_viewSpace, float3 a_normal, float3 a_normalView, float3 a_baseSample, float4 a_rmaosSample)
	{
		const TruePBRRecord::Row row = a_draw.row;
		const float3 vertexColor = FO4TruePBR::TruePBRPrepass::VertexColorWeight(a_input.encodedColor);
		float4 rmaos = FO4TruePBR::TruePBRPrepass::ScaleRmaos(a_rmaosSample, row);
		rmaos.x *= FO4TruePBR::TruePBRPrepass::BackFaceRoughnessScale(row, !a_draw.backFace);
		FO4TruePBR::TruePBRPrepass::Surface base = FO4TruePBR::TruePBRPrepass::Decode(a_baseSample, rmaos, vertexColor);
		const float3 normalDx = ddx(a_normal);
		const float3 normalDy = ddy(a_normal);
		if ((row.flags & (TruePBRRecord::Foliage | TruePBRRecord::Tree)) != 0)
			base.roughness = FO4TruePBR::PBR::FilterFoliageRoughness(base.roughness, normalDx, normalDy);

		FO4TruePBR::Surface surface = (FO4TruePBR::Surface)0;
		surface.active = true;
		surface.foliageOpacity = 1.0;
		surface.interlayerEta = 1.0;
		surface.material.BaseColor = base.baseColor;
		surface.material.Roughness = base.roughness;
		surface.material.F0 = base.f0;
		surface.material.AO = base.ao;
		FO4TruePBR::PBRFlags = row.flags & TruePBRRecord::ShadedLobes;
		[branch] if (FO4TruePBR::PBRFlags != 0)
		{
			// Lighting.hlsl:2563-2566: this coat map ignores the march.
			const float2 featureUv = (row.flags & TruePBRRecord::InterlayerParallax) != 0 ? a_input.texCoord : a_draw.uv;
			TruePBRFeatureBytes::Samples features = TruePBRFeatures::Sample(row, ForwardLane.w, featureUv, a_draw.coatSample, vertexColor, base.baseColor);
			const float3x3 frame = mul(a_viewSpace, a_draw.frame);
			TruePBRFeatures::Geometry geometry = (TruePBRFeatures::Geometry)0;
			geometry.normal = FO4GBuffer::EncodeViewNormal(a_normalView);
			geometry.frame = frame;
			geometry.interlayer = a_draw.interlayer;
			geometry.entryNormal = mul(a_viewSpace, a_draw.entryNormal);
			geometry.thin = (row.flags & TruePBRRecord::ThinNormals) != 0;
			geometry.faceNormal = mul(a_viewSpace, a_draw.faceNormal);
			geometry.pixel = uint2(a_input.position.xy);
			geometry.uv = a_input.texCoord;
			TruePBRFeatures::AddGeometry(features, row, ForwardLane.w, geometry);
			FO4TruePBR::ApplyRecord(surface, row, a_draw.backFace, features);
#if MODELSPACENORMALS
			surface.glintFrame = TruePBRGlint::Basis(a_normalView);
#else
			surface.glintFrame = transpose(frame);
			surface.glintFrame[0] = normalize(surface.glintFrame[0]);
			surface.glintFrame[1] = normalize(surface.glintFrame[1]);
			surface.glintFrame[2] = normalize(surface.glintFrame[2]);
#endif
		}
		return surface;
	}

	float3 AddLight(FO4TruePBR::Surface a_surface, float3 a_normal, float3 a_view, float3 a_light, float3 a_color, float a_detailedShadow, float a_softShadow)
	{
		float3 diffuse, unscaled;
		FO4TruePBR::Direct(a_surface, a_normal, a_view, a_light, a_color, a_detailedShadow, a_softShadow, 1.0, true, diffuse, unscaled);
		return diffuse * a_surface.material.BaseColor + unscaled;
	}

	float3 Emission(Draw a_draw, PSInput a_input)
	{
#if defined(GLOWMAP)
		[branch] if ((a_draw.row.flags & TruePBRRecord::HasEmissive) != 0) return FO4TruePBR::TruePBRPrepass::Emission(SAMPLE_MATERIAL(glowTexture, glowSampler, a_draw.uv).xyz, geometryData[3].yzw, asfloat(ForwardLane.z), a_input.encodedColor);
#else
		// Upstream decals emit white at scale 1 (TruePBR.cpp:1837-1877).
		[branch] if ((ForwardLane.w & PrepassLaneTexture::Emissive) != 0) return FO4TruePBR::TruePBRPrepass::Emission(SAMPLE_MATERIAL(g_tPbrEmissive, diffuseSampler, a_draw.uv).xyz, 1.0, 1.0, a_input.encodedColor);
#endif
		return 0.0;
	}

	// FO4: this family has no ambient; reflections are its only indirect light.
	float3 Shade(Draw a_draw, PSInput a_input, float3 a_viewDirection, float3 a_baseSample, float4 a_rmaosSample, float3 a_normalSample, float a_shadow)
	{
#if MODELSPACENORMALS
		const float3 normal = normalize(a_normalSample.xzy) * (a_draw.flip ? -1.0 : 1.0);
#else
		const float3 normal = normalize(mul(a_draw.frame, a_normalSample));
#endif
		const float3x3 viewSpace = TruePBRGlint::Basis(-a_viewDirection);
		const float3 normalView = normalize(mul(viewSpace, normal));
		const float3 view = float3(0.0, 0.0, -1.0);
		const FO4TruePBR::Surface surface = MakeSurface(a_draw, a_input, viewSpace, normal, normalView, a_baseSample, a_rmaosSample);

		const float shadow = FO4TruePBR::FoliageSunShadow(surface, a_shadow, 1.0);
		float3 color = AddLight(surface, normalView, view, mul(viewSpace, geometryData[0].xyz), geometryData[1].xyz, shadow * a_draw.parallaxShadow, shadow);
		const uint lights = min(uint(max(PointLightColor[0].w, 0.0)), 6u);
		for (uint i = 0; i < lights; ++i) {
			const float3 toLight = PointLightPosition[i].xyz - a_input.worldPosition.xyz;
			const float lightDistance = length(toLight);
			const float falloff = saturate(lightDistance / PointLightPosition[i].w);
			const float attenuation = pow(1.0 - falloff * falloff, 2.2);
			color += AddLight(surface, normalView, view, mul(viewSpace, toLight / max(lightDistance, 1e-6)), PointLightColor[i].xyz * attenuation, 1.0, 1.0);
		}

#ifdef DYNAMIC_CUBEMAPS
		[branch] if (DynamicCubemaps::IsUsable())
		{
			const float3 reflected = mul(reflect(-view, FO4TruePBR::ViewerNormal(surface, normalView, view)), viewSpace);
			const float3 direction = float3(dot(LightingToWorld[0].xyz, reflected), dot(LightingToWorld[1].xyz, reflected), dot(LightingToWorld[2].xyz, reflected));
			const float roughness = surface.material.Roughness;
			const DynamicCubemaps::Environment environment = DynamicCubemaps::SampleEnvironmentDirection(direction, roughness, LinearSampler, FO4_SKYLIGHTING_SPECULAR_ROUGHNESS(0.0, 0.0, roughness));
			color += FO4TruePBR::IndirectLobes(surface, normalView, view).specular * (environment.environment + environment.sky);
		}
#endif
		return color + Emission(a_draw, a_input);
	}
}
#endif
