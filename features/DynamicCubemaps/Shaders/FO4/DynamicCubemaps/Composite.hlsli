#ifndef DYNAMIC_CUBEMAPS_COMPOSITE_HLSLI
#define DYNAMIC_CUBEMAPS_COMPOSITE_HLSLI

#include "FO4/ImageBasedLightingConsumer.hlsli"
#include "FO4/SkylightingConsumer.hlsli"

// FO4's composite feature resources occupy the lower slots.
#define DYNAMIC_CUBEMAPS_ENVIRONMENT_REGISTER t39
#define DYNAMIC_CUBEMAPS_REFLECTIONS_REGISTER t40
#include "FO4/DynamicCubemaps/DynamicCubemaps.hlsli"
#undef DYNAMIC_CUBEMAPS_ENVIRONMENT_REGISTER
#undef DYNAMIC_CUBEMAPS_REFLECTIONS_REGISTER

// FO4: IBL builds pair the specular lobe with visibility.
#ifdef IBL
#	define FO4_SPECULAR_LOBE(skylightingSpecular) skylightingSpecular.specular
#else
#	define FO4_SPECULAR_LOBE(skylightingSpecular) skylightingSpecular
#endif

namespace DynamicCubemaps
{
	// FO4: box-mipped twin of the reflections cube for native envmaps.
	TextureCube<float3> SharpReflectionsTexture : register(t41);

	struct Surface
	{
		float3 positionView;
		float3 normalView;
	};

	struct Environment
	{
		float3 environment;
		float3 sky;
	};

	Environment SampleEnvironmentDirection(float3 direction, float roughness, SamplerState probeSampler,
		Skylighting::SpecularVisibility skylighting, float3 positionMS = 0.0)
	{
		Environment result;
		result.environment = 0.0;
		result.sky = 0.0;
		float level = saturate(roughness) * 8.0;
		float3 debugColor;
		if (TryGetDebugEnvironment(direction, probeSampler, debugColor)) {
			result.environment = debugColor;
			return result;
		}
		float3 envSample = EnvTexture.SampleLevel(probeSampler, direction, level);
		float3 fullSample = EnvReflectionsTexture.SampleLevel(probeSampler, direction, level);
		float3 skySample = max(0.0, fullSample - envSample);
		// DeferredCompositeCS.hlsl:216; FO4 scales by the DALC.
		const float3 ambientSpecular = Color::RGBToLuminance(FO4SharedData::GetAmbientLinear(direction)) * Color::ReflectionNormalisationScale;
#ifdef IBL
		[branch] if (SharedData::iblSettings.EnableIBL)
		{
			if (SharedData::iblSettings.DALCMode >= 2) {
				float envLum = Color::RGBToLuminance(EnvTexture.SampleLevel(probeSampler, direction, 15));
				result.environment = ColorManagement::SceneToLinear(envSample / max(envLum, 0.001) * ambientSpecular);
				result.environment *= SharedData::iblSettings.DALCAmount;
#	ifdef SKYLIGHTING
				if (SharedData::iblSettings.DALCMode == 3)
					result.environment *= skylighting.visibility;
#	endif
			} else {
				float3 ratio = ImageBasedLighting::GetCachedIBLRatio();
				result.environment = ColorManagement::SceneToLinear(envSample * ratio) *
				                     SharedData::iblSettings.EnvIBLScale;
			}
			result.sky = SharedData::InInterior ? 0.0 : ColorManagement::SceneToLinear(skySample) * SharedData::iblSettings.SkyIBLScale;
			float3 reflections = ColorManagement::SceneToLinear(fullSample) * SharedData::iblSettings.SkyIBLScale;
#	ifdef SKYLIGHTING
			result.sky *= skylighting.specular;
			reflections *= skylighting.specular;
#	endif
			// The fallback is linear, so each part takes its own share.
			result.environment = ImageBasedLighting::ApplyAmbientReflectionFallback(result.environment, 0.0, 0.0, positionMS);
			result.sky = ImageBasedLighting::ApplyAmbientReflectionFallback(0.0, result.sky, reflections, positionMS);
		}
		else
#endif
		{
			// DeferredCompositeCS.hlsl:263-293.
			// FO4: upstream's INTERIOR permutation is the runtime interior flag.
			[branch] if (SharedData::InInterior)
			{
				float envLum = Color::RGBToLuminance(EnvTexture.SampleLevel(probeSampler, direction, 15));
				result.environment = ColorManagement::SceneToLinear(envSample / max(envLum, 0.001) * ambientSpecular);
			}
			else
			{
#ifdef SKYLIGHTING
				const float skylightingSpecular = FO4_SPECULAR_LOBE(skylighting);
				float3 reflections = 0.0;
				[branch] if (skylightingSpecular > 0.0)
				{
					float lum = Color::RGBToLuminance(EnvReflectionsTexture.SampleLevel(probeSampler, direction, 15));
					reflections = ColorManagement::SceneToLinear(fullSample / max(lum, 0.001) * ambientSpecular);
				}
				float3 env = 0.0;
				[branch] if (skylightingSpecular < 1.0)
				{
					float lum = Color::RGBToLuminance(EnvTexture.SampleLevel(probeSampler, direction, 15));
					env = ColorManagement::SceneToLinear(envSample / max(lum, 0.001) * ambientSpecular * skylightingSpecular);
				}
				result.environment = lerp(env, reflections, skylightingSpecular);
#else
				float lum = Color::RGBToLuminance(EnvReflectionsTexture.SampleLevel(probeSampler, direction, 15));
				result.environment = ColorManagement::SceneToLinear(fullSample / max(lum, 0.001) * ambientSpecular);
#endif
			}
		}
		return result;
	}

	Environment SampleEnvironment(Surface surface, float roughness, SamplerState probeSampler)
	{
		float3 normalWS = normalize(FrameBuffer::ViewToWorld(surface.normalView, false));
		float3 viewWS = normalize(FrameBuffer::ViewToWorld(-surface.positionView, false));
		float3 direction = reflect(-viewWS, normalWS);
		return SampleEnvironmentDirection(direction, roughness, probeSampler,
			FO4_SKYLIGHTING_SPECULAR_ROUGHNESS(surface.positionView, surface.normalView, roughness), FrameBuffer::ViewToWorld(surface.positionView));
	}
}

#endif
