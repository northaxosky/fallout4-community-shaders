#ifndef FO4_SSS_CONSUMER
#define FO4_SSS_CONSUMER

#include "FO4/Depth.hlsli"

namespace SubsurfaceScattering
{
	// FO4: set after SSS blurred this frame; otherwise the stock skin blur runs.
	cbuffer Consumer : register(b9)
	{
		bool Produced;
		// FO4: the INI turned native SSS off; SSS forces its passes on for the hook.
		bool NativeDisabled;
		uint2 pad;
	};

	bool Scattered(float rawDepth) { return Produced && !FO4Depth::IsFirstPerson(rawDepth); }
}

// FO4: skip stock blur where SSS ran (not first person) or the INI is off.
#define FO4_SSS_IF_SCATTERED(rawDepth, statement) [branch] if (SubsurfaceScattering::NativeDisabled || SubsurfaceScattering::Scattered(rawDepth)) statement

#ifdef SSGI
#	include "FO4/ForwardPosition.hlsli"
#	include "FO4/GBufferViews.hlsli"
#	include "FO4/ScreenSpaceGIConsumer.hlsli"

namespace SubsurfaceScattering
{
	float3 ComposeSSGI(float2 pixelPosition, float3 color)
	{
		const int3 texel = int3(int2(pixelPosition), 0);
		return ScreenSpaceGI::ComposeDiffuse(pixelPosition, FO4Forward::SceneViewPosition(pixelPosition), (float3x3)FrameBuffer::CameraViewInverse,
			FO4GBufferViews::Albedo.Load(texel).xyz, color, 0.0, FO4GBufferViews::Emissive.Load(texel).w);
	}
}
// FO4: PrepareCS took SSGI off this skin; upstream also adds it after the blur.
#	define FO4_SSS_COMPOSE_SSGI(rawDepth, pixelPosition, color) [branch] if (SubsurfaceScattering::Scattered(rawDepth)) color = SubsurfaceScattering::ComposeSSGI(pixelPosition, color)
#else
#	define FO4_SSS_COMPOSE_SSGI(rawDepth, pixelPosition, color)
#endif
#endif
