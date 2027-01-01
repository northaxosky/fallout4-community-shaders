#ifndef FO4_EFFECT_LIGHTING_CONSUMER
#define FO4_EFFECT_LIGHTING_CONSUMER

#include "FO4/EffectGlass.hlsli"

// Scene lighting replaces DLightColor only with a feature that shapes it.
#if defined(LIGHTING) && (defined(SKYLIGHTING) || defined(TERRAIN_SHADOWS) || defined(VOLUMETRIC_SHADOWS) || defined(CLOUD_SHADOWS) || defined(IBL))
#	define FO4_EFFECT_LIGHTING
#endif
// FO4: soft falloff volume; TEXTURE implies TEXCOORD.
#if !defined(LIGHTING) && defined(VC) && defined(NORMALS) && defined(TEXTURE) && defined(FALLOFF) && defined(SOFT) && defined(GRAYSCALE_TO_ALPHA) && (defined(TERRAIN_SHADOWS) || defined(CLOUD_SHADOWS))
#	define FO4_EFFECT_FALLOFF_SHADOW
#endif

#if defined(FO4_EFFECT_LIGHTING) || defined(FO4_EFFECT_FALLOFF_SHADOW)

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

	// FO4: with every consumer off effects keep DLightColor, as if unloaded.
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
		return SceneLightingEnabled() ? GetAuthoredColorScale(light) : 1.0;
	}

	float3 GetLightingColor(float3 dLightColor, float3 screenPosition, row_major float4x4 firstPersonInverse FO4_EFFECT_GLASS_PARAMS)
	{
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
#		endif

		// Scene light, not DLightColor, so sun and ambient features reach effects.
		// FO4: effectLightingMult is 1, so SuppressExternalEmittance changes nothing.
		float3 dirColor = ShadowSampling::GetDirectionalLighting() * Color::EffectLightingScale;
		float3 ambientColor = sceneAmbientColor * Color::EffectLightingScale;

		float3 viewDirection = normalize(worldPosition.xyz);

		float unusedSurfaceShadow;
		float dirShadow = 1.0;

		const bool inWorld = (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld);

		[branch] if (inWorld && ShadowSampling::HasDirectionalShadows() && SunShadowEnabled())
			dirShadow = ShadowSampling::Get3DFilteredShadow(worldPosition.xyz, viewDirection, screenPosition.xy, unusedSurfaceShadow);

		dirColor *= dirShadow;
#		if defined(FO4_EFFECT_GLASS)
		[branch] if (glass.active)
			dirColor = FO4EffectGlass::AddLight(glass, SharedData::DirLightDirection.xyz, dirColor, highlight);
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

#	if defined(FO4_EFFECT_FALLOFF_SHADOW)
	float3 GetLightingShadow(float3 color, float3 screenPosition, float depth)
	{
		// FO4: with no world shadow source the volume keeps its stock color.
		[branch] if (!WorldShadow::Active()) return color;
		float3 viewPosition = FO4Forward::ViewPosition(screenPosition);
		float3 worldPosition = FrameBuffer::ViewToWorld(viewPosition);

		static const uint sampleCount = 8;
		static const float rcpSampleCount = 1.0 / float(sampleCount);

		float noise = Random::InterleavedGradientNoise(screenPosition.xy, SharedData::FrameCount);

		// Enough for sky statics
		float maxDistance = max(0, SharedData::GetScreenDepth(FO4Depth::ProjectionDepth(depth)));
		float viewRayLength = 2048.0;
		float3 viewDirection = normalize(worldPosition);
		float3 startPosition = worldPosition - viewDirection * viewRayLength;
		float3 endPosition = worldPosition + viewDirection * min(maxDistance, viewRayLength);

		float shadow = 1.0;

		const bool inWorld = (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld);

		if (inWorld && !SharedData::InInterior) {
			shadow = 0.0;
			for (uint i = 0; i < sampleCount; i++) {
				float t = (float(i) + noise) * rcpSampleCount;
				float3 samplePositionWS = lerp(startPosition, endPosition, t);
				shadow += ShadowSampling::GetWorldShadow(samplePositionWS, FrameBuffer::CameraPosAdjust.xyz);
			}
			shadow *= rcpSampleCount;
		}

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
