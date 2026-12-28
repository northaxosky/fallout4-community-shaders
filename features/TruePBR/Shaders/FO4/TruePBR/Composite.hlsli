#ifndef FO4_TRUE_PBR_COMPOSITE_HLSLI
#define FO4_TRUE_PBR_COMPOSITE_HLSLI

#include "FO4/ForwardPosition.hlsli"
#include "FO4/GBuffer.hlsli"
#include "FO4/TruePBR/Lighting.hlsli"
#ifdef SSGI
#	include "FO4/ScreenSpaceGIConsumer.hlsli"
#endif
#ifdef DYNAMIC_CUBEMAPS
#	include "FO4/DynamicCubemaps/Composite.hlsli"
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
			[flatten] if (surface.filmGloss > gloss)
			{
				environmentSurface.normalView = surface.filmNormal;
				gloss = surface.filmGloss;
			}
#	ifdef SKYLIGHTING
			// The cached sample is the lit normal's, which can face away.
			[branch] if (surface.thinNormals)
				Skylighting::ProbesSampled = false;
#	endif
			const DynamicCubemaps::Environment environment = DynamicCubemaps::SampleEnvironment(environmentSurface, 1.0 - gloss, a_sampler);
			radiance = environment.environment + environment.sky;
#	ifdef SSGI
			radiance = ScreenSpaceGI::ComposeSpecular(a_pixelPosition, (float3x3)FrameBuffer::CameraViewInverse, viewDirection, radiance,
				gloss, FO4GBufferViews::Emissive.Load(texel).w);
#	endif
			radiance = weight * lerp(radiance, ScreenReflection.xyz, ScreenReflection.w);
		}
		return radiance;
	}
#endif
}
#endif
