#ifndef FO4_ENVIRONMENT_REFLECTION_HLSLI
#define FO4_ENVIRONMENT_REFLECTION_HLSLI

#include "FO4/DynamicCubemaps/Composite.hlsli"
#include "FO4/GBufferViews.hlsli"
#ifdef SSGI
#	include "FO4/ScreenSpaceGIConsumer.hlsli"
#endif

namespace FO4Reflection
{
	// DeferredCompositeCS.hlsl:205-316, before the lobe's weight.
	float3 Radiance(float2 a_pixelPosition, DynamicCubemaps::Surface a_surface, float a_gloss, SamplerState a_sampler)
	{
		const DynamicCubemaps::Environment environment = DynamicCubemaps::SampleEnvironment(a_surface, 1.0 - a_gloss, a_sampler);
		float3 radiance = environment.environment + environment.sky;
#ifdef SSGI
		radiance = ScreenSpaceGI::ComposeSpecular(a_pixelPosition, (float3x3)FrameBuffer::CameraViewInverse, normalize(-a_surface.positionView), radiance,
			a_gloss, FO4GBufferViews::Emissive.Load(int3(int2(a_pixelPosition), 0)).w);
#endif
		return radiance;
	}
}
#endif
