#ifndef FO4_SCREEN_SPACE_SHADOW_CONSUMER
#define FO4_SCREEN_SPACE_SHADOW_CONSUMER

#include "FO4/Depth.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "ScreenSpaceShadows/ScreenSpaceShadows.hlsli"

// FO4: SSS toggles live; first person is gated to match its forward lighting.
bool FO4ScreenSpaceShadowApplies(float rawDepth)
{
	return FO4SharedData::EnabledScreenSpaceShadows != 0 && ((FO4SharedData::EnabledScreenSpaceShadows & 4u) != 0 || !FO4Depth::IsFirstPerson(rawDepth));
}

// Average the contact mask on the receiver. A depth jump at a silhouette
// must not pull the foreground shadow onto the surface behind it.
float2 FO4FilterContactShadow(Texture2D<float4> depthTexture, int2 pixel, float depth)
{
	float2 sum = 4.0 * ScreenSpaceShadows::ScreenSpaceShadowsTexture.Load(int3(pixel, 0));
	uint width, height;
	depthTexture.GetDimensions(width, height);
	float weight = 4.0;
	const bool firstPerson = FO4Depth::IsFirstPerson(depth);
	const float centre = FO4Depth::ProjectionDepth(depth, firstPerson);
	float scale = 64.0 / max(1.0 - centre, 1e-4);
	[unroll] for (int y = -1; y <= 1; ++y)
	{
		[unroll] for (int x = -1; x <= 1; ++x)
		{
			if (x == 0 && y == 0)
				continue;
			// Rotate the footprint to sample both one- and two-pixel offsets.
			int3 tap = int3(pixel + int2(2 * x + y, 2 * y - x), 0);
			// Outside the texture a load returns zero, which can pass the first-person depth test.
			if (any(uint2(tap.xy) >= uint2(width, height)))
				continue;
			float z = depthTexture.Load(tap).r;
			// The weapon and world occupy separate ranges of the packed depth.
			if (FO4Depth::IsFirstPerson(z) != firstPerson)
				continue;
			float delta = abs(FO4Depth::ProjectionDepth(z, firstPerson) - centre);
			float w = (x == 0 || y == 0 ? 2.0 : 1.0) * saturate(1.0 - delta * scale);
			sum += w * ScreenSpaceShadows::ScreenSpaceShadowsTexture.Load(tap);
			weight += w;
		}
	}
	return sum / weight;
}

float2 FO4ScreenSpaceShadowVisibility(Texture2D<float4> depthTexture, float3 position, float rawDepth, float lightAngle)
{
	[branch] if (!FO4ScreenSpaceShadowApplies(rawDepth)) return 1.0.xx;
	if ((FO4SharedData::EnabledScreenSpaceShadows & 2u) != 0) {
		// Apply the thin-surface grazing fade to the receiving side. The second
		// channel tracks transmission and must survive on backlit foliage.
		float2 mask = FO4FilterContactShadow(depthTexture, int2(position.xy), rawDepth);
		return lerp(1.0.xx, mask, saturate(4.0 * abs(lightAngle)));
	}
	return ScreenSpaceShadows::GetScreenSpaceShadows(position, 0.0.xx, 0.0);
}

// Lighting.hlsl:2975-2978: x scales the direct shadow, y transmitted light.
float2 FO4SurfaceContactShadow(Texture2D<float4> depthTexture, float3 position, float rawDepth, float lightAngle)
{
	const float2 visibility = FO4ScreenSpaceShadowVisibility(depthTexture, position, rawDepth, lightAngle);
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
