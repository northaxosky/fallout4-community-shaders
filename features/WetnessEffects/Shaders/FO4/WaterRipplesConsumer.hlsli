#ifndef FO4_WATER_RIPPLES_CONSUMER
#define FO4_WATER_RIPPLES_CONSUMER

#include "Common/Shading.hlsli"
#include "FO4/WetnessRain.hlsli"
#include "WetnessEffects/WetnessEffects.hlsli"

namespace FO4WaterRipples
{
	float3 Apply(float3 normal, float3 positionWS, float2 parallaxOffset)
	{
		static const float3 Up = float3(0.0, 0.0, 1.0);
		float maxDistance = SharedData::wetnessEffectsSettings.RaindropFxRange * SharedData::wetnessEffectsSettings.RaindropFxRange * 3;
		float distance = dot(positionWS, positionWS);
		[branch] if (normal.z > 0 && SharedData::wetnessEffectsSettings.Raining > 0.0 && SharedData::wetnessEffectsSettings.EnableRaindropFx && distance < maxDistance)
		{
			float occlusion = FO4Wetness::Occlusion(positionWS, Up);
			occlusion *= occlusion;
			[branch] if (occlusion > 0.05)
			{
				float strength = occlusion * occlusion * saturate((1 - distance / maxDistance) * 3);
				float3 ripplePosition = positionWS + normal * 16;
				ripplePosition.xy += parallaxOffset;
				// Upstream computes splashes too, but its water only reads the normal.
				float4 raindrops = WetnessEffects::GetRainDrops(ripplePosition + FrameBuffer::CameraPosAdjust.xyz, SharedData::wetnessEffectsSettings.Time, normal, strength, float2(0.0, 0.0), true, false);
				normal = ReorientNormal(normalize(raindrops.xyz), normal);
				// FO4: the live cube is black below the horizon, seen from above.
				if (positionWS.z < 0.0)
					normal = FO4Wetness::AboveHorizon(normal, Up, normalize(-positionWS));
			}
		}
		return normal;
	}
}

#endif
