#ifndef FO4_SCREEN_SPACE_SHADOW_CONSUMER
#define FO4_SCREEN_SPACE_SHADOW_CONSUMER

#include "FO4/Depth.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "ScreenSpaceShadows/ScreenSpaceShadows.hlsli"

// FO4: SSS toggles live; first person is gated to match its forward lighting.
bool FO4ScreenSpaceShadowApplies(float rawDepth)
{
	return FO4SharedData::EnabledScreenSpaceShadows != 0 && !FO4Depth::IsFirstPerson(rawDepth);
}

// Lighting.hlsl:2975-2978: x scales the direct shadow, y transmitted light.
float2 FO4SurfaceContactShadow(float3 position, float rawDepth, float lightAngle)
{
	[branch] if (!FO4ScreenSpaceShadowApplies(rawDepth)) return 1.0.xx;
	const float2 visibility = ScreenSpaceShadows::GetScreenSpaceShadows(position, 0.0.xx, 0.0);
	return lightAngle >= 0.0 ? visibility.xx : float2(1.0, visibility.y);
}

// Lighting.hlsl:2961-2972: the visible face decides, not the bent normal.
float2 FO4ThinSurfaceContactShadow(float3 position, float rawDepth, float faceLightAngle, bool splitsTransmission)
{
	[branch] if (!FO4ScreenSpaceShadowApplies(rawDepth)) return 1.0.xx;
	float2 shadow = ScreenSpaceShadows::GetThinSurfaceScreenSpaceShadow(position, 0.0.xx, 0.0, faceLightAngle);
	[branch] if (!splitsTransmission)
	{
		const float2 visibility = ScreenSpaceShadows::GetScreenSpaceShadows(position, 0.0.xx, 0.0);
		shadow.y = faceLightAngle >= 0.0 ? visibility.x : visibility.y;
	}
	return shadow;
}
#endif
