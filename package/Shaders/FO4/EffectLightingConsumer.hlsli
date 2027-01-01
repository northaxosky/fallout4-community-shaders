#ifndef FO4_EFFECT_LIGHTING_CONSUMER
#define FO4_EFFECT_LIGHTING_CONSUMER

#include "FO4/EffectGlass.hlsli"

// Scene lighting replaces DLightColor only with a feature that shapes it.
#if defined(LIGHTING) && (defined(SKYLIGHTING) || defined(TERRAIN_SHADOWS) || defined(VOLUMETRIC_SHADOWS) || defined(CLOUD_SHADOWS) || defined(IBL))
#	define FO4_EFFECT_LIGHTING
#endif
// FO4: TEXTURE implies TEXCOORD. The palette and sky flags are compile-time descriptors.
#if !defined(LIGHTING) && defined(VC) && defined(NORMALS) && defined(TEXTURE) && defined(FALLOFF) && defined(SOFT) && defined(GRAYSCALE_TO_ALPHA)
#	if defined(TERRAIN_SHADOWS) || defined(CLOUD_SHADOWS)
#		define FO4_EFFECT_FALLOFF_SHADOW
#	endif
#	if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS) && !defined(GRAYSCALE_TO_COLOR) && !defined(SKY_OBJECT) &&    \
		!defined(PARTICLES) && !defined(STRIP_PARTICLES) && !defined(MEMBRANE) && !defined(ADDBLEND) && !defined(MULTBLEND) && \
		!defined(MULTBLEND_DECAL) && !defined(ALPHA_TEST) && !defined(SKINNED) && !defined(ENVCUBE_RAIN) && !defined(ENVCUBE_SNOW)
#		define FO4_PRESET_VOLUMETRIC_FOG
#	endif
#endif

#if defined(FO4_EFFECT_LIGHTING) || defined(FO4_EFFECT_FALLOFF_SHADOW) || defined(FO4_PRESET_VOLUMETRIC_FOG)

#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/ForwardPosition.hlsli"
#	if defined(FO4_EFFECT_LIGHTING) && defined(SKYLIGHTING)
#		include "FO4/SkylightingConsumer.hlsli"
#	endif

#	include "FO4/EffectShadowSampling.hlsli"
#	include "FO4/WorldShadowConsumer.hlsli"

namespace FO4EffectLighting
{
	// Unlit share kept under a light: all from unit luminance up, less below.
	float GetAuthoredColorScale(float3 light)
	{
		return saturate(Color::RGBToLuminance(light));
	}

#	if defined(FO4_EFFECT_LIGHTING)
	// FO4: features toggle live; a disabled scaler skips its lookups.
	bool SunShadowEnabled()
	{
		bool enabled = false;
#		if defined(FO4_WORLD_SHADOW)
		enabled = WorldShadow::Active();
#		endif
#		if defined(VOLUMETRIC_SHADOWS)
		enabled = enabled || FO4SharedData::EnabledVolumetricShadows != 0;
#		endif
		return enabled;
	}

	bool SkylightingEnabled()
	{
#		if defined(SKYLIGHTING)
		return FO4SharedData::EnabledSkylighting != 0;
#		else
		return false;
#		endif
	}

	bool PresetSkyOnly()
	{
#		if defined(SKYLIGHTING)
#			if defined(IBL)
		if (SharedData::iblSettings.EnableIBL)
			return false;
#			endif
		return (FO4SharedData::EnabledSkylighting & 2u) != 0 && !SunShadowEnabled();
#		else
		return false;
#		endif
	}

#		if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS) && defined(CLOUD_SHADOWS) && defined(ENVMAP) &&                   \
			defined(NORMALS) && defined(TEXTURE) && defined(FALLOFF) && !defined(PARTICLES) && !defined(STRIP_PARTICLES) &&            \
			!defined(VC) && !defined(SOFT) && !defined(RGB_FALLOFF) && !defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && \
			!defined(ADDBLEND) && !defined(MULTBLEND) && !defined(MULTBLEND_DECAL) && !defined(PREMULTIPLY_ALPHA) &&                   \
			!defined(MEMBRANE) && !defined(PIPBOY_SCREEN) && !defined(PARTICLE_DISTORTION) && !defined(ENVCUBE_RAIN) && !defined(ENVCUBE_SNOW)
#			define FO4_PRESET_CLOUD_MATERIAL
	// FO4: a preset cloud shadow changes sun visibility on reflective falloff materials.
	// It must not replace DLightColor or rescale the part that ignores lighting.
	bool PresetCloudOnly()
	{
#			if defined(IBL)
		if (SharedData::iblSettings.EnableIBL)
			return false;
#			endif
#			if defined(TERRAIN_SHADOWS)
		if (SharedData::terraOccSettings.EnableTerrainShadow)
			return false;
#			endif
#			if defined(VOLUMETRIC_SHADOWS)
		if (FO4SharedData::EnabledVolumetricShadows)
			return false;
#			endif
		return FO4SharedData::PresetMaterials && FO4SharedData::PresetCloudShadows &&
		       SharedData::cloudShadowsSettings.Opacity > 0.0 && !SkylightingEnabled() &&
		       (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld) != 0;
	}
#		endif

	bool SceneLightingEnabled()
	{
		bool enabled = SkylightingEnabled() || SunShadowEnabled();
#		if defined(IBL)
		enabled = enabled || SharedData::iblSettings.EnableIBL;
#		endif
		return enabled;
	}

	float GetUnlitScale(float3 light)
	{
#		ifdef FO4_PRESET_CLOUD_MATERIAL
		if (PresetCloudOnly())
			return 1.0;
#		endif
		return SceneLightingEnabled() && !PresetSkyOnly() ? GetAuthoredColorScale(light) : 1.0;
	}

#		if defined(SKYLIGHTING)
	// A visibility change should preserve the material's lighting at full exposure.
	// Bound the estimated ambient share per channel before applying occlusion.
	float3 ApplySkyVisibility(float3 authored, float3 sceneAmbient, float visibility)
	{
		float3 direct, ambient;
		ShadowSampling::ExtractLightingWithAmbient(authored, sceneAmbient, direct, ambient);
		return direct + ColorManagement::SceneColor::ScaleByLinear(min(ambient, authored), saturate(visibility));
	}
#		endif

	float3 GetLightingColor(float3 dLightColor, float3 screenPosition, row_major float4x4 firstPersonInverse)
	{
#		ifdef FO4_PRESET_PARTICLE
		if (FO4SharedData::PresetMaterials)
			dLightColor *= SharedData::enbSettings.ParticleLightingInfluence;
#		endif
		[branch] if (!SceneLightingEnabled()) return dLightColor;
		float3 viewPosition = FO4Forward::ViewPosition(screenPosition, firstPersonInverse);
		float3 worldPosition = FrameBuffer::ViewToWorld(viewPosition);

		const float3 sceneAmbientColor = ShadowSampling::GetAmbientLighting(worldPosition);

#		if defined(SKYLIGHTING)
		float skylightingDiffuse = 1.0;
		[branch] if (!SharedData::InInterior && SkylightingEnabled())
		{
			float3 positionMSSkylight = worldPosition;

			sh2 skylightingSH = Skylighting::SampleNoBias(positionMSSkylight);
			skylightingDiffuse = Skylighting::EvaluateDiffuse(skylightingSH, float3(0, 0, 1), Skylighting::GetFadeOutFactor(positionMSSkylight));
		}
		if (PresetSkyOnly())
			return ApplySkyVisibility(dLightColor, sceneAmbientColor, skylightingDiffuse);
#		endif

		// The other lighting features use the scene sun and ambient terms.
		// FO4: effectLightingMult is 1, so SuppressExternalEmittance changes nothing.
		float3 dirColor = ShadowSampling::GetDirectionalLighting() * Color::EffectLightingScale;
		float3 ambientColor = sceneAmbientColor * Color::EffectLightingScale;
#		ifdef FO4_PRESET_PARTICLE
		if (FO4SharedData::PresetMaterials) {
			dirColor *= SharedData::enbSettings.ParticleLightingInfluence;
			ambientColor *= SharedData::enbSettings.ParticleAmbientInfluence;
		}
#		endif

		float3 viewDirection = normalize(worldPosition.xyz);

		float unusedSurfaceShadow;
		float dirShadow = 1.0;

		const bool inWorld = (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld);

		[branch] if (inWorld && ShadowSampling::HasDirectionalShadows() && SunShadowEnabled())
			dirShadow = ShadowSampling::Get3DFilteredShadow(worldPosition.xyz, viewDirection, screenPosition.xy, unusedSurfaceShadow);

#		ifdef FO4_PRESET_CLOUD_MATERIAL
		if (PresetCloudOnly()) {
			float3 direct, ambient;
			ShadowSampling::ExtractLightingWithAmbient(dLightColor, sceneAmbientColor, direct, ambient);
			return dLightColor - direct * (1.0 - saturate(dirShadow));
		}
#		endif
		dirColor *= dirShadow;
#		if defined(FO4_EFFECT_GLASS)
		dirColor = FO4EffectGlass::AddLight(SharedData::DirLightDirection.xyz, dirColor);
#		endif

#		if defined(SKYLIGHTING)
#			if defined(IBL)
		if (!SharedData::iblSettings.EnableIBL)
#			endif
		{
			ambientColor = ColorManagement::SceneColor::ScaleByLinear(ambientColor, skylightingDiffuse);
		}
#		endif

		return dirColor + ambientColor;
	}
#	endif

#	if defined(FO4_EFFECT_FALLOFF_SHADOW) || defined(FO4_PRESET_VOLUMETRIC_FOG)
	// The long fog ray uses terrain and cloud shadows. The short lighting ray above also uses VSM.
	float GetViewRayShadow(float3 worldPosition, float2 screenPosition, float depth)
	{
#		if defined(FO4_WORLD_SHADOW)
		const bool enabled = WorldShadow::Active();
#		else
		const bool enabled = false;
#		endif
		const bool inWorld = (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld);
		[branch] if (!enabled || !inWorld || SharedData::InInterior || SharedData::HideSky || SharedData::InMapMenu) return 1.0;

		static const uint sampleCount = 8;
		static const float rcpSampleCount = 1.0 / float(sampleCount);

		float noise = Random::InterleavedGradientNoise(screenPosition, SharedData::FrameCount);

		// Enough for sky statics
		float maxDistance = max(0, SharedData::GetScreenDepth(FO4Depth::ProjectionDepth(depth)));
		float viewRayLength = 2048.0;
		float3 viewDirection = worldPosition * rsqrt(max(dot(worldPosition, worldPosition), 1e-8));
		float3 startPosition = worldPosition - viewDirection * viewRayLength;
		float3 endPosition = worldPosition + viewDirection * min(maxDistance, viewRayLength);

		float shadow = 0.0;
		for (uint i = 0; i < sampleCount; i++) {
			float t = (float(i) + noise) * rcpSampleCount;
			float3 samplePositionWS = lerp(startPosition, endPosition, t);
			shadow += ShadowSampling::GetWorldShadow(samplePositionWS, FrameBuffer::CameraPosAdjust.xyz);
		}
		return shadow * rcpSampleCount;
	}
#	endif

#	if defined(FO4_EFFECT_FALLOFF_SHADOW)
	float3 GetLightingShadow(float3 color, float3 worldPosition, float shadow)
	{
		// FO4: no shadowVariance output or EXP_HEIGHT_FOG attenuation; neither exists.
		float3 sceneLight = ShadowSampling::GetSceneLightingColor(worldPosition);
		float3 shadowedLight = max(sceneLight - ShadowSampling::GetDirectionalLighting() * (1.0 - shadow), 0.0);
		// Luminance keeps hue: a per-channel ratio tints opposite a colored light.
		return color * Color::RGBToLuminance(shadowedLight) / max(Color::RGBToLuminance(sceneLight), EPSILON_DIVISION) * GetAuthoredColorScale(sceneLight);
	}
#	endif
}
#endif

// FO4: the unlit share keeps its stock tokens without scene lighting.
#if defined(FO4_EFFECT_LIGHTING)
#	define FO4_EFFECT_UNLIT(color, light) ((color) * FO4EffectLighting::GetUnlitScale(light))
#else
#	define FO4_EFFECT_UNLIT(color, light) (color)
#endif
#endif
