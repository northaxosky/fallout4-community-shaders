#ifndef FO4_TRUE_PBR_LIGHTING_HLSLI
#define FO4_TRUE_PBR_LIGHTING_HLSLI

#include "FO4/GBuffer.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "FO4/TruePBR/Adapter.hlsli"
#include "FO4/TruePBR/FeatureBytes.hlsli"
#include "FO4/TruePBR/Record.h"
#include "WetnessEffects/WetnessEffects.hlsli"

namespace FO4TruePBR
{
	// Upstream's PBRWrappedLightingAmount default (GrassLighting.h:37).
	static const float GrassWrap = 0.5;

	struct Surface
	{
		bool active;
		bool grass;
		MaterialProperties material;
		float3 coatNormal;    // at the undisplaced UV; Prepare settles it
		float interlayerEta;  // 1 does not refract
		bool thinNormals;
		float3 faceNormal;
		float foliageOpacity;  // 1 leaves sun and sky occlusion alone
		float3x3 glintFrame;
		float3 filmNormal;
		float filmGloss;  // 0 holds no water
		float3 baseView;  // what the layer under a coat sees
		PBR::ThinSurface sheet;
		IndirectLobeWeights lobes;
	};

	bool IsPixel(float a_class)
	{
		return FO4SharedData::EnabledTruePBR != 0 && TruePBRRecord::IsClassTag(a_class);
	}

	bool IsPixelAt(float2 a_pixelPosition)
	{
		return IsPixel(FO4GBufferViews::Material.Load(int3(int2(a_pixelPosition), 0)).w);
	}

	// Lighting.hlsl:2537-2602; the prepass sampled, the record scales.
	void DecodeLobes(inout Surface a_surface, TruePBRRecord::Row a_row, TruePBRFeatureBytes::Samples a_samples)
	{
		[branch] if ((PBRFlags & PBR::Flags::Subsurface) != 0)
		{
			a_surface.material.SubsurfaceColor = a_row.subsurfaceColor * Color::LinearSRGBToWorking(TransferFunctions::Gamma22ToLinear(a_samples.features0.xyz));
			a_surface.material.Thickness = a_row.subsurfaceOpacity * a_samples.features0.w;
			a_surface.material.SubsurfaceBalance = a_row.subsurfaceBalance;
			// RunGrass.hlsl:886-887: grass passes sky light as foliage does.
			[branch] if (PBR::IsFoliageMaterial(PBRFlags) || a_surface.grass)
				a_surface.foliageOpacity = a_surface.material.Thickness;
		}
		[branch] if (a_surface.thinNormals)
			a_surface.faceNormal = FO4GBuffer::DecodeViewNormal(a_samples.features1.xy);
		[branch] if ((PBRFlags & PBR::Flags::TwoLayer) != 0)
		{
			a_surface.material.CoatColor = a_row.coatColor * Color::LinearSRGBToWorking(TransferFunctions::Gamma22ToLinear(a_samples.features0.xyz));
			a_surface.material.CoatStrength = a_row.coatStrength * a_samples.features0.w;
			a_surface.material.CoatRoughness = a_row.coatRoughness * a_samples.features1.w;
			a_surface.material.CoatF0 = a_row.coatSpecularLevel;
			a_surface.coatNormal = FO4GBuffer::DecodeViewNormal(a_samples.features1.xy);
			if (a_samples.features1.z < 0.5)
				a_surface.interlayerEta = TruePBRRecord::InterlayerEta(a_row.coatSpecularLevel, a_surface.material.CoatStrength);
		}
		[branch] if ((PBRFlags & PBR::Flags::Fuzz) != 0)
		{
			a_surface.material.FuzzColor = Color::LinearSRGBToWorking(a_row.fuzzColor) * Color::LinearSRGBToWorking(TransferFunctions::Gamma22ToLinear(TruePBRFeatureBytes::FuzzColor(a_samples, PBRFlags)));
			a_surface.material.FuzzWeight = a_row.fuzzWeight * a_samples.features1.w;
			a_surface.material.FuzzRoughness = TruePBRFeatureBytes::FuzzRoughness(a_samples, PBRFlags, a_row.fuzzRoughness);
		}
		[branch] if ((PBRFlags & PBR::Flags::Glint) != 0)
		{
			const TruePBRGlint::Cell cell = TruePBRGlint::Decode(a_samples.features1, a_surface.thinNormals, a_row.glint.z);
			a_surface.material.GlintLogMicrofacetDensity = TruePBRGlint::LogDensity(a_row.glint);
			a_surface.material.GlintMicrofacetRoughness = cell.roughness;
			a_surface.material.Noise = cell.slopeOffset.x;
			a_surface.material.GlintDensityRandomization = cell.slopeOffset.y;
			a_surface.material.GlintCache = cell.count;
		}
	}

	// PBRFlags holds the pixel's lobes; a_row is its record.
	void ApplyRecord(inout Surface a_surface, TruePBRRecord::Row a_row, bool a_backFace, TruePBRFeatureBytes::Samples a_samples)
	{
		a_surface.thinNormals = (PBRFlags & TruePBRRecord::ThinNormals) != 0;
		a_surface.material.ThinSurfaceSpecularWeight = saturate(a_backFace ? a_row.thinSurfaceBackSpecularWeight : a_row.thinSurfaceSpecularWeight);
		DecodeLobes(a_surface, a_row, a_samples);
	}

	// a_material is MRT3: R is 1 - roughness, W the class tag.
	Surface Decode(float2 a_pixelPosition, float4 a_material, float3 a_normal)
	{
		Surface surface = (Surface)0;
		surface.active = IsPixel(a_material.w);
		surface.grass = surface.active && TruePBRRecord::IsGrassClassTag(a_material.w);
		surface.foliageOpacity = 1.0;
		surface.interlayerEta = 1.0;
		PBRFlags = 0;
		[branch] if (surface.active)
		{
			const int3 texel = int3(int2(a_pixelPosition), 0);
			const float4 f0 = FO4GBufferViews::F0.Load(texel);
			const float4 albedo = FO4GBufferViews::Albedo.Load(texel);
			const float4 aux = FO4GBufferViews::Aux.Load(texel);
			surface.material.BaseColor = albedo.xyz;
			surface.material.Roughness = clamp(1.0 - a_material.x, PBR::Constants::MinRoughness, PBR::Constants::MaxRoughness);
			surface.material.F0 = f0.xyz;
			surface.material.AO = aux.z;
			const uint record = TruePBRRecord::UnpackId(f0.w);
			const TruePBRFeatureBytes::Samples samples = TruePBRFeatureBytes::Unpack(albedo, FO4GBufferViews::Environment.Load(texel), a_material, aux);
			[branch] if (record == TruePBRRecord::FilmId)
			{
				[branch] if (!TruePBRRecord::IsBlendedClassTag(a_material.w))
				{
					float3 normalWS;
					TruePBRFeatureBytes::DecodeFilm(samples, normalWS, surface.filmGloss);
					surface.filmNormal = normalize(FrameBuffer::WorldToView(normalWS, false));
				}
			}
			else if (record != 0)
			{
				const uint flags = TruePBRRecord::Records[record].flags;
				PBRFlags = (surface.grass ? TruePBRRecord::GrassFlags(flags) : flags) & TruePBRRecord::ShadedLobes;
			}
			[branch] if (PBRFlags != 0)
			{
				ApplyRecord(surface, TruePBRRecord::Records[record], TruePBRRecord::UnpackBackFace(f0.w), samples);
				[branch] if ((PBRFlags & PBR::Flags::Glint) != 0)
					surface.glintFrame = TruePBRGlint::Frame(a_normal);
			}
		}
		return surface;
	}

	// Lighting.hlsl:3080,3550.
	float FuzzNdotV(float a_NdotV)
	{
		return clamp(abs(a_NdotV), PBR::IsThinSurfaceMaterial(PBRFlags) ? 0.0 : EPSILON_DOT_CLAMP, 1.0);
	}

	// Lighting.hlsl:2473-2474: only reflections face the viewer.
	float3 ViewerNormal(Surface a_surface, float3 a_normal, float3 a_viewDirection)
	{
		return a_surface.thinNormals ? PBR::GetThinSurfaceNormal(a_normal, a_viewDirection) : a_normal;
	}

	WetnessEffects::SurfaceWetnessState Film(Surface a_surface)
	{
		return WetnessEffects::InitSurfaceWetnessState(a_surface.filmNormal, 1.0 - a_surface.filmGloss);
	}

	IndirectLobeWeights IndirectLobes(Surface a_surface, float3 a_normal, float3 a_viewDirection)
	{
		IndirectContext context = (IndirectContext)0;
		context.worldNormal = ViewerNormal(a_surface, a_normal, a_viewDirection);
		context.vertexNormal = context.worldNormal;
		context.viewDir = a_viewDirection;

		a_surface.material.Fuzz = PBR::CreateFuzzLayer(a_surface.material, FuzzNdotV(dot(a_normal, a_viewDirection)));
		IndirectLobeWeights weights;
		PBR::GetIndirectLobeWeights(weights, context, a_surface.material);
		// Lighting.hlsl:3573-3575,4012: water reflects over what passes it.
		[branch] if (a_surface.filmGloss > 0.0)
		{
			const float3 water = WetnessEffects::ApplySurfaceWetnessIndirectLobeWeights(weights.diffuse, weights.specular, Film(a_surface), a_viewDirection);
			weights.specular += water;
		}
		return weights;
	}

	// Lighting.hlsl:1683,3074-3082: what every light of the pixel shares.
	void Prepare(inout Surface a_surface, float3 a_normal, float3 a_viewDirection)
	{
		a_surface.baseView = a_viewDirection;
		[branch] if (a_surface.interlayerEta < 1.0)
			a_surface.baseView = -refract(-a_viewDirection, a_surface.coatNormal, a_surface.interlayerEta);
		[branch] if ((PBRFlags & PBR::Flags::CoatNormal) == 0)
			a_surface.coatNormal = a_normal;
		const float NdotV = dot(a_normal, a_surface.baseView);
		[branch] if (!PBR::IsThinSurfaceMaterial(PBRFlags))
			a_surface.material.DirectSpecularEnergyCompensation = BRDF::GGXEnergyCompensation(a_surface.material.Roughness, PBR::GetDirectSpecularNdotV(NdotV), a_surface.material.F0);
		a_surface.material.Fuzz = PBR::CreateFuzzLayer(a_surface.material, FuzzNdotV(NdotV));
		PBR::CacheFuzzLTC(a_surface.material.Fuzz, a_normal, a_surface.baseView, FuzzNdotV(NdotV));
		[branch] if (a_surface.grass)
			a_surface.sheet = PBR::CreateThinSurface(a_surface.material, FuzzNdotV(NdotV), true, false);
	}

	Surface DecodeLit(float2 a_pixelPosition, float4 a_material, float3 a_normal, float3 a_viewDirection)
	{
		Surface surface = Decode(a_pixelPosition, a_material, a_normal);
		[branch] if (surface.active)
			surface.lobes = IndirectLobes(surface, a_normal, a_viewDirection);
		return surface;
	}

	// Lighting.hlsl:2963-2972: contact shadows of a sheet cut the front side only.
	bool SplitsTransmission(Surface a_surface)
	{
		return a_surface.thinNormals && !PBR::IsFoliageMaterial(PBRFlags);
	}

	// FO4: x pi matches legacy Lambert. a_surface is prepared for this view.
	void DirectLight(Surface a_surface, float3 a_normal, float3 a_viewDirection, float3 a_lightDirection, float3 a_lightColor,
		float a_detailedShadow, float a_softShadow, float a_transmissionShadow, bool a_hasSpecular, out float3 a_diffuse, out float3 a_specular)
	{
		// Lighting.hlsl:2888-2891,3210-3213.
		float3 baseLight = a_lightDirection;
		[branch] if (a_surface.interlayerEta < 1.0 && dot(a_lightDirection, a_surface.coatNormal) > 0.0)
			baseLight = -refract(-a_lightDirection, a_surface.coatNormal, a_surface.interlayerEta);

		DirectContext context = (DirectContext)0;
		context.worldNormal = a_normal;
		context.vertexNormal = a_normal;
		context.viewDir = a_surface.baseView;
		context.lightDir = baseLight;
		context.halfVector = normalize(a_surface.baseView + baseLight);
		context.lightColor = a_lightColor;
		context.detailedShadow = a_detailedShadow;
		context.softShadow = a_softShadow;
		const bool splitsTransmission = SplitsTransmission(a_surface);
		context.frontTransmissionVisibility = splitsTransmission ? a_transmissionShadow : 1.0;
		context.backTransmissionVisibility = a_surface.thinNormals && !a_surface.grass ? PBR::GetThinSurfaceBackTransmissionVisibility(a_surface.faceNormal, a_lightDirection) : 1.0;
		context.coatWorldNormal = a_surface.coatNormal;
		context.coatViewDir = a_viewDirection;
		context.coatLightDir = a_lightDirection;
		context.coatHalfVector = normalize(a_viewDirection + a_lightDirection);
		// LightingEval.hlsli:40-47.
		context.coatLightColor = a_lightColor * ((PBRFlags & PBR::Flags::InterlayerParallax) != 0 ? a_softShadow : a_detailedShadow);

		const MaterialProperties material = a_surface.material;
		DirectLightingOutput lighting;
		// RunGrass.hlsl:797: grass takes no micro shadows.
		[branch] if (a_surface.grass)
			PBR::GetDirectLightInputThinSurface(lighting, context, material, a_surface.sheet, true, GrassWrap);
		else PBR::GetDirectLightInput(lighting, context, material, a_surface.glintFrame, 0.0);
		// LightingEval.hlsli:213-236.
		[branch] if (a_surface.filmGloss > 0.0)
		{
			float3 water = 0.0;
			WetnessEffects::ApplySurfaceWetnessDirectLighting(Film(a_surface), a_viewDirection, a_lightDirection, context.coatLightColor, 1.0, lighting.diffuse, lighting.specular, water);
			lighting.specular += water;
		}
		// Lighting.hlsl:3593-3611: only the base diffuse takes the base color.
		a_diffuse = lighting.diffuse * material.BaseColor;
		[branch] if ((PBRFlags & PBR::Flags::ColoredCoat) != 0)
			a_diffuse = lerp(a_diffuse, material.CoatColor * lighting.coatDiffuse, material.CoatStrength);
		a_diffuse += lighting.transmission * (splitsTransmission ? 1.0 : a_transmissionShadow);
		a_diffuse *= Math::PI;
		a_specular = a_hasSpecular ? lighting.specular * Math::PI : 0.0;
	}

	// Lighting.hlsl:3035-3048; a_leakCap is the probes' view of the sun.
	float FoliageSunShadow(Surface a_surface, float a_shadow, float a_leakCap)
	{
		if (!PBR::IsFoliageMaterial(PBRFlags))
			return a_shadow;
		return PBR::GetFoliageShadowVisibility(a_shadow, a_surface.foliageOpacity, a_leakCap);
	}

	// Lighting.hlsl:976-981; RunGrass.hlsl:757-758.
	bool UsesProbeSunShadow(Surface a_surface)
	{
		return (PBR::IsFoliageMaterial(PBRFlags) || a_surface.grass) && (PBRFlags & PBR::Flags::Subsurface) != 0;
	}

	// Skylighting and SSGI take upstream's indirect diffuse weight.
	void ExportIndirect(float2 a_pixelPosition, float3 a_viewDirection, inout float3 a_normal, inout float3 a_albedo, inout float a_skyOpacity)
	{
		const int3 texel = int3(int2(a_pixelPosition), 0);
		const float4 material = FO4GBufferViews::Material.Load(texel);
		[branch] if (IsPixel(material.w))
		{
			// SSGI's normal faces the viewer; the light passes took ambient at this one.
			a_normal = FO4GBuffer::DecodeViewNormal(FO4GBufferViews::Normal.Load(texel).xy);
			const Surface surface = Decode(a_pixelPosition, material, a_normal);
			a_albedo = IndirectLobes(surface, a_normal, a_viewDirection).diffuse;
			a_skyOpacity = surface.foliageOpacity;
		}
	}
}

#endif
