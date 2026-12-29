#ifndef FO4_TRUE_PBR_COMPOSITE_HLSLI
#define FO4_TRUE_PBR_COMPOSITE_HLSLI

#include "FO4/ForwardPosition.hlsli"
#include "FO4/GBuffer.hlsli"
#include "FO4/TruePBR/Lighting.hlsli"
#ifdef DYNAMIC_CUBEMAPS
#	include "FO4/EnvironmentReflection.hlsli"
#endif

namespace FO4TruePBR
{
	// FO4: scene radiance a puddle's march hit; W is its confidence.
	static float4 ScreenReflection = 0.0;

#ifdef DYNAMIC_CUBEMAPS
	// DeferredCompositeCS.hlsl:205-316.
	float3 Reflection(float2 a_pixelPosition, SamplerState a_sampler)
	{
		const int3 texel = int3(int2(a_pixelPosition), 0);
		const float3 normalView = FO4GBuffer::DecodeViewNormal(FO4GBufferViews::Normal.Load(texel).xy);
		const Surface surface = Decode(a_pixelPosition, FO4GBufferViews::Material.Load(texel), normalView);
		const float3 viewPosition = FO4Forward::SceneViewPosition(a_pixelPosition);
		const float3 viewDirection = normalize(-viewPosition);
		const float3 weight = IndirectLobes(surface, normalView, viewDirection).specular;
		float3 radiance = 0.0;
		[branch] if (any(weight > 0.0))
		{
			DynamicCubemaps::Surface environmentSurface;
			environmentSurface.positionView = viewPosition;
			environmentSurface.normalView = ViewerNormal(surface, normalView, viewDirection);
			float gloss = 1.0 - surface.material.Roughness;
			// Lighting.hlsl:4013-4017: one reflection serves the smoother surface.
			[flatten] if (surface.film.gloss > gloss)
			{
				environmentSurface.normalView = surface.film.normal;
				gloss = surface.film.gloss;
			}
#	ifdef SKYLIGHTING
			// The cached sample is the lit normal's, which can face away.
			[branch] if (surface.thinNormals)
				Skylighting::ProbesSampled = false;
#	endif
			radiance = FO4Reflection::Radiance(a_pixelPosition, environmentSurface, gloss, a_sampler);
			radiance = weight * lerp(radiance, ScreenReflection.xyz, ScreenReflection.w);
		}
		return radiance;
	}
#endif
}
#endif
