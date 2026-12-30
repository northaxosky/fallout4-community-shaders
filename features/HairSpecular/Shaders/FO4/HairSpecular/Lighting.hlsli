#ifndef FO4_HAIR_SPECULAR_LIGHTING_HLSLI
#define FO4_HAIR_SPECULAR_LIGHTING_HLSLI

// FO4: the substrate binds FrameBuffer and SharedData for the hair code.
#include "Common/Random.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "FO4/ShaderFixes.hlsli"
#include "Hair/HairShading.hlsli"

namespace FO4Hair
{
	// The Marschner inputs of one pixel; T is the strand in view space.
	struct Surface
	{
		bool active;
		float3 tangent;
		float3 baseColor;
		float3 albedo;
		float strand;
	};

	bool IsPixel(float a_class)
	{
		return SharedData::hairSpecularSettings.Enabled != 0 && FO4GBufferViews::IsHair(a_class);
	}

	// a_material is MRT3 as stored: xyz the strand, w the class.
	float3 Tangent(float4 a_material)
	{
		return normalize(ShaderFixes::HairDirection(a_material));
	}

	Surface Decode(float2 a_pixelPosition, float4 a_material)
	{
		Surface surface = (Surface)0;
		surface.active = IsPixel(a_material.w);
		[branch] if (surface.active)
		{
			surface.tangent = Tangent(a_material);
			const float4 albedo = FO4GBufferViews::Albedo.Load(int3(int2(a_pixelPosition), 0));
			// FO4: MRT0 already carries the hair tint from the gradient remap.
			surface.albedo = albedo.xyz;
			// FO4: MRT0 alpha is the strand texel the primary hair lobe clamps by.
			surface.strand = albedo.w;
			surface.baseColor = Hair::GetHairBaseColor(surface.albedo);
		}
		return surface;
	}

	// FO4: lights work in view space; the shared march takes world space.
	float SelfShadow(float2 a_pixelPosition, float3 a_viewPosition, float3 a_lightDirection)
	{
		const float noise = Random::InterleavedGradientNoise(a_pixelPosition, SharedData::FrameCount);
		return Hair::HairSelfShadow(FrameBuffer::ViewToWorld(a_viewPosition), FrameBuffer::ViewToWorld(a_lightDirection, false), noise);
	}

	// FO4: non-specular lights keep diffuse; a_shadow tints, callers apply it.
	float3 Direct(Surface a_surface, float2 a_pixelPosition, float3 a_viewPosition, float3 a_lightDirection, float3 a_lightColor,
		float a_shadow, bool a_specular, float2 a_disk)
	{
		float3 specular;
		float3 diffuse;
		Hair::GetHairMarschnerDirect(a_surface.tangent, a_lightDirection, normalize(-a_viewPosition), SharedData::hairSpecularSettings.HairGlossiness,
			a_surface.baseColor, a_lightColor / max(a_shadow, 1e-4), SelfShadow(a_pixelPosition, a_viewPosition, a_lightDirection) * a_shadow, a_disk, specular, diffuse);
		return (a_specular ? specular + diffuse : diffuse) * a_surface.strand;
	}

	float3 AmbientNormal(float3 a_tangent, float3 a_viewPosition)
	{
		return Hair::GetHairFacingNormal(a_tangent, normalize(-a_viewPosition));
	}

	// Upstream's hair albedo target: the lobe weights.
	float3 IndirectAlbedo(Surface a_surface, float3 a_viewPosition)
	{
		return Hair::GetHairMarschnerIndirect(a_surface.tangent, normalize(-a_viewPosition), SharedData::hairSpecularSettings.HairGlossiness,
				   a_surface.baseColor) *
		       a_surface.strand;
	}

	// FO4: the composite multiplies the albedo back in.
	float3 IndirectThroughput(Surface a_surface, float3 a_viewPosition)
	{
		return IndirectAlbedo(a_surface, a_viewPosition) / max(a_surface.albedo, 1e-6);
	}

	// FO4: swaps the albedo the composite applies for the hair color.
	float3 BaseColorThroughput(Surface a_surface)
	{
		return a_surface.baseColor / max(a_surface.albedo, 1e-6);
	}

	Surface Load(float2 a_pixelPosition)
	{
		return Decode(a_pixelPosition, FO4GBufferViews::Material.Load(int3(int2(a_pixelPosition), 0)));
	}
}
#endif
