#ifndef FO4_LIGHT_LIMIT_FIX_FORWARD_HLSLI
#define FO4_LIGHT_LIMIT_FIX_FORWARD_HLSLI

#include "FO4/EffectGlass.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "FO4/LightLimitFixConsumer.hlsli"
#include "FO4/LinearSampler.hlsli"
#include "FO4/Permutation.hlsli"

#include "LightLimitFix/LightLimitFix.hlsli"

namespace FO4LightLimitFix
{
	// FO4: spot cone beside each clustered light, indexed like the light list.
	struct Cone
	{
		float3 direction;
		float cosHalfAngle;
		float exponent;
		uint3 pad;
	};

	StructuredBuffer<Cone> Cones : register(t34);

	// FO4: health-gated; otherwise forward consumers keep native lanes.
	bool UseClusteredLights()
	{
		return FO4SharedData::EnabledLightLimitFix != 0 &&
		       (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld) != 0;
	}

	// FO4: native effect cone term; exponent 0 means no cone.
	float GetConeAttenuation(uint lightIndex, float3 lightPosition, float3 fragmentPosition)
	{
		Cone cone = Cones[lightIndex];
		[branch] if (cone.exponent == 0) return 1.0;
		float cosine = saturate(dot(normalize(fragmentPosition - lightPosition), cone.direction));
		float t = saturate(1.0 - (1.0 - cosine) / (1.0 - cone.cosHalfAngle));
		return min(pow(t, cone.exponent), 1.0);
	}

	bool HasLocalShadow(LightLimitFix::Light light)
	{
		return (light.lightFlags & LightLimitFix::LightFlags::LocalShadow) != 0;
	}

	// FO4: match DFLight's distance fade and dark HALFOMNI back half.
	float GetLocalShadow(LightLimitFix::Light light, float3 viewPosition, float3 worldPosition, float3 towardLight, float noise)
	{
		float shadow = LightLimitFix::GetLocalShadowWithLightFade(LinearSampler, light.localShadowIndex, worldPosition, FrameBuffer::CameraPosAdjust.xyz, towardLight, false, noise, 0.0);
		float distanceFade = saturate(dot(viewPosition, viewPosition) / LightLimitFix::LocalShadows[light.localShadowIndex].Params2.z);
		distanceFade *= distanceFade;
		distanceFade *= distanceFade;
		distanceFade *= distanceFade;
		return shadow * (1.0 - distanceFade);
	}

	// Reads the filtered cube lookup only where the light adds something.
	float3 ApplyLocalShadow(LightLimitFix::Light light, float3 color, float3 viewPosition, float3 worldPosition, float3 towardLight, float2 screenPosition)
	{
		[branch] if (max(color.x, max(color.y, color.z)) > 1e-4)
			color *= GetLocalShadow(light, viewPosition, worldPosition, towardLight, Random::InterleavedGradientNoise(screenPosition, SharedData::FrameCount));
		return color;
	}

	// FO4: native effect point-light lane, without upstream's pi and 0.5.
	float3 GetEffectLightColor(uint lightIndex, LightLimitFix::Light light, float3 viewPosition, float3 worldPosition, float2 screenPosition)
	{
		float3 lightPosition = light.positionWS.xyz;
		float3 lightDirection = lightPosition - worldPosition;
		float distance = length(lightDirection);
		float x = saturate(distance * light.invRadius);
		float attenuation = GetAttenuation(light, distance, pow(1.0 - x * x, 2.2));
		float3 color = GetLinearColor(light.color, light.lightFlags) * light.fade * attenuation;
		// FO4: the local shadow carries the spot falloff; skip the cone.
		[branch] if (HasLocalShadow(light)) return ApplyLocalShadow(light, color, viewPosition, worldPosition, lightDirection / max(distance, 1e-5), screenPosition);
		return color * GetConeAttenuation(lightIndex, lightPosition, worldPosition);
	}

	bool GetClusterLights(float3 viewPosition, out uint lightOffset, out uint lightCount)
	{
		uint clusterIndex = 0;
		lightOffset = 0;
		lightCount = 0;
		// A wider first-person FOV can project past the world view's edge.
		float2 uv = clamp(FrameBuffer::ViewToUV(viewPosition), 0.0, 1.0 - 0.5 * SharedData::BufferDim.zw);
		if (!LightLimitFix::GetClusterIndex(uv, viewPosition.z, clusterIndex))
			return false;
		lightCount = LightLimitFix::lightGrid[clusterIndex].lightCount;
		lightOffset = LightLimitFix::lightGrid[clusterIndex].offset;
		return true;
	}

	// FO4: shadow casters light forward passes only through a local shadow.
	bool IsClusterLightSkipped(LightLimitFix::Light light)
	{
		return LightLimitFix::IsLightIgnored(light) || ((light.lightFlags & LightLimitFix::LightFlags::ShadowCaster) != 0 && !HasLocalShadow(light));
	}

	float3 GetEffectLighting(float3 viewPosition, float3 worldPosition, float2 screenPosition, out uint lightCount FO4_EFFECT_GLASS_PARAMS)
	{
		float3 result = 0.0;
		uint lightOffset;
		GetClusterLights(viewPosition, lightOffset, lightCount);
		[loop] for (uint i = 0; i < lightCount; i++)
		{
			uint clusteredLightIndex = LightLimitFix::lightList[lightOffset + i];
			LightLimitFix::Light light = LightLimitFix::lights[clusteredLightIndex];
			if (IsClusterLightSkipped(light))
				continue;
			const float3 color = GetEffectLightColor(clusteredLightIndex, light, viewPosition, worldPosition, screenPosition);
#if defined(FO4_EFFECT_GLASS)
			[branch] if (glass.active)
				highlight += FO4EffectGlass::GetHighlight(glass, normalize(light.positionWS.xyz - worldPosition), color);
#endif
			result += color;
		}
		return result;
	}

	// FO4: native water specular lane; the caller applies Fresnel.
	float3 GetWaterSpecularLighting(float3 viewPosition, float3 worldPosition, float3 normal, float specularPower, float2 screenPosition)
	{
		float3 viewDirection = normalize(worldPosition);
		float3 result = 0.0;
		uint lightOffset, lightCount;
		GetClusterLights(viewPosition, lightOffset, lightCount);
		[loop] for (uint i = 0; i < lightCount; i++)
		{
			LightLimitFix::Light light = LightLimitFix::lights[LightLimitFix::lightList[lightOffset + i]];
			if (IsClusterLightSkipped(light) || (light.lightFlags & LightLimitFix::LightFlags::NoWater) != 0)
				continue;
			float3 lightDirection = light.positionWS.xyz - worldPosition;
			float distance = length(lightDirection);
			float x = saturate(distance * light.invRadius);
			float attenuation = GetAttenuation(light, distance, 1.0 - x * x);
			float3 towardLight = normalize(lightDirection);
			float3 H = normalize(towardLight - viewDirection);
			float3 lightColor = GetLinearColor(light.color, light.lightFlags) * GuardedPow(saturate(dot(H, normal)), specularPower) * light.fade * attenuation;
			[branch] if (HasLocalShadow(light)) lightColor = ApplyLocalShadow(light, lightColor, viewPosition, worldPosition, towardLight, screenPosition);
			result += lightColor;
		}
		return result;
	}
}
#endif
