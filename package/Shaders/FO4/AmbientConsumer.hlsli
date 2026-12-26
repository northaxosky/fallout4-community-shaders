#ifndef FO4_AMBIENT_CONSUMER
#define FO4_AMBIENT_CONSUMER

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/ImageBasedLightingConsumer.hlsli"
#include "FO4/PresetLighting.hlsli"
#include "FO4/SkylightingConsumer.hlsli"

// Single replacement point for the vanilla diffuse ambient.
#ifdef IBL
#	define FO4_AMBIENT_VANILLA_DIFFUSE(ambient, normalView, viewPosition) FO4IBL::Diffuse(ambient, normalView, viewPosition)
#else
#	define FO4_AMBIENT_VANILLA_DIFFUSE(ambient, normalView, viewPosition) (ambient)
#endif

namespace FO4Ambient
{
	// FO4 compresses the weather's six directions into a first-order gradient.
	// Adjust the reconstructed Y- pole before IBL and use the same term for GI.
	float3 PresetAmbient(float3 color, float3 normalWS)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		float amount = FO4SharedData::PresetLight.w;
		[branch] if (amount != 0.0 && normalWS.y < 0.0)
		{
			float3 side = FO4SharedData::GetAmbientLinear(float3(0, -1, 0));
			return max(0.0, color + (FO4Preset::Desaturate(side, amount) - side) * (normalWS.y * normalWS.y));
		}
#endif
		return color;
	}

	// Use the same diffuse term when GI separates it from the lighting buffer.
	float3 ScaleDiffuse(float3 color)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		return color * FO4SharedData::PresetAmbient;
#else
		return color;
#endif
	}

	// Cosine-weighted fractions of the upper and lower hemispheres.
	float3 SkyDiffuse(float3 normalWS)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		return lerp(FO4SharedData::PresetSkyBottom.rgb, FO4SharedData::PresetSkyTop.rgb, saturate(0.5 + 0.5 * normalWS.z));
#else
		return 0;
#endif
	}

	float3 BaseDiffuse(float3 vanillaAmbient, float3 normalView, float3 viewPosition)
	{
		return FO4_AMBIENT_SKYLIGHTING(FO4_AMBIENT_VANILLA_DIFFUSE(vanillaAmbient, normalView, viewPosition));
	}

	float3 Diffuse(float3 vanillaAmbient, float3 normalView, float3 viewPosition)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		float3 normalWS = FrameBuffer::ViewToWorld(normalView, false);
		vanillaAmbient = PresetAmbient(vanillaAmbient, normalWS);
		// Sky ambient is an independent source, including when the weather gradient is off.
		float3 graded = ScaleDiffuse(FO4_AMBIENT_VANILLA_DIFFUSE(vanillaAmbient, normalView, viewPosition));
		return FO4_AMBIENT_SKYLIGHTING(graded + SkyDiffuse(normalWS));
#else
		return BaseDiffuse(vanillaAmbient, normalView, viewPosition);
#endif
	}

	float SpecularRoughness(float roughness)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		// GGX uses roughness squared for alpha. Approximate a scaled exponent via alpha squared.
		if (FO4SharedData::PresetPower != 1.0)
			return saturate(roughness * rsqrt(sqrt(max(FO4SharedData::PresetPower, 0.0001))));
#endif
		return roughness;
	}

	float3 ScaleSpecular(float3 color)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		return color * FO4SharedData::PresetSpecular;
#else
		return color;
#endif
	}

	// The reflected gradient uses the same encoded intensity as diffuse ambient.
	float3 Specular(float3 vanillaAmbient)
	{
		return ScaleDiffuse(FO4_AMBIENT_SKYLIGHTING(vanillaAmbient));
	}

#ifdef FO4CS_SUBSTRATE
	float3 DiffuseAlbedo(float3 viewPosition, float3 normalWS, float3 albedo, float vertexAO)
	{
		float3 vanillaDALC = PresetAmbient(FO4SharedData::GetAmbientLinear(normalWS), normalWS);
		float3 positionMS = FrameBuffer::ViewToWorld(viewPosition);
		float3 ambientScale = 1.0;
		float skylightingDiffuse = 1.0;
#	ifdef SKYLIGHTING
		// FO4: one probe fetch feeds both the ambient scale and the IBL occlusion.
		[branch] if (FO4SharedData::EnabledSkylighting != 0)
		{
			sh2 skylightingSH = Skylighting::SampleProbes(positionMS, normalWS);
			// FO4: lighting scaled the ambient addend; scale the separated term too.
			ambientScale = Skylighting::GetAmbientScale(skylightingSH, positionMS, normalWS, albedo, vertexAO);
			skylightingDiffuse = Skylighting::GetCompositeDiffuse(skylightingSH, positionMS, normalWS);
		}
#	endif
		float3 ambient = vanillaDALC * albedo * ambientScale;
#	ifdef IBL
		[branch] if (SharedData::iblSettings.EnableIBL)
		{
			// FO4: the lighting replay and the occluded chroma share one evaluation.
			ImageBasedLighting::DiffuseIBLTerms ibl = ImageBasedLighting::GetDiffuseIBLTerms(vanillaDALC, -normalWS);
			ambient = ImageBasedLighting::GetDiffuseIBL(ibl, positionMS) * albedo * ambientScale;
			float3 directionalAmbientColor = ImageBasedLighting::GetDiffuseIBLOccluded(ibl, skylightingDiffuse, positionMS) * albedo;
			directionalAmbientColor = Color::RGBToYCoCg(directionalAmbientColor);
			// FO4: no Masks.z; the lighting replay above supplies the luminance it wrote.
			directionalAmbientColor.x = Color::RGBToYCoCg(ambient).x;
			ambient = max(0, Color::YCoCgToRGB(directionalAmbientColor));
		}
#	endif
		return ScaleDiffuse(ambient) + SkyDiffuse(normalWS) * albedo * ambientScale;
	}
#endif
}
#endif
