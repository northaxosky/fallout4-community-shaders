#ifndef FO4_HAIR_FILM_COMPOSITE_HLSLI
#define FO4_HAIR_FILM_COMPOSITE_HLSLI

#include "FO4/ForwardPosition.hlsli"
#include "FO4/GBuffer.hlsli"
#include "FO4/HairFilmConsumer.hlsli"
#ifdef DYNAMIC_CUBEMAPS
#	include "FO4/EnvironmentReflection.hlsli"

namespace FO4HairFilm
{
	// Lighting.hlsl:4012-4017.
	float3 Reflection(float2 a_pixelPosition, float a_class, SamplerState a_sampler)
	{
		const float3 normalView = FO4GBuffer::DecodeViewNormal(FO4GBufferViews::Normal.Load(int3(int2(a_pixelPosition), 0)).xy);
		const FO4WaterFilm::Film film = Load(a_pixelPosition, a_class, normalView);
		float3 radiance = 0.0;
		[branch] if (film.gloss > 0.0)
		{
			DynamicCubemaps::Surface surface;
			surface.positionView = FO4Forward::SceneViewPosition(a_pixelPosition);
			surface.normalView = film.normal;
			float3 throughput = 1.0;
			float3 weight = 0.0;
			FO4WaterFilm::ApplyIndirect(film, normalize(-surface.positionView), throughput, weight);
			radiance = weight * FO4Reflection::Radiance(a_pixelPosition, surface, film.gloss, a_sampler);
		}
		return radiance;
	}
}
#endif
#endif
