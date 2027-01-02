#ifndef FO4_WATER_FILM_HLSLI
#define FO4_WATER_FILM_HLSLI

#include "WetnessEffects/WetnessEffects.hlsli"

// Upstream's water lobe over a surface the G-buffer holds.
namespace FO4WaterFilm
{
	struct Film
	{
		float3 normal;  // view space
		float gloss;    // 0 holds no water
	};

	WetnessEffects::SurfaceWetnessState State(Film a_film)
	{
		return WetnessEffects::InitSurfaceWetnessState(a_film.normal, 1.0 - a_film.gloss);
	}

	// LightingEval.hlsli:213-236.
	void ApplyDirect(Film a_film, float3 a_viewDirection, float3 a_lightDirection, float3 a_lightColor, inout float3 a_diffuse, inout float3 a_specular)
	{
		[branch] if (a_film.gloss > 0.0)
		{
			float3 water = 0.0;
			WetnessEffects::ApplySurfaceWetnessDirectLighting(State(a_film), a_viewDirection, a_lightDirection, a_lightColor, 1.0, a_diffuse, a_specular, water);
			a_specular += water;
		}
	}

	// Lighting.hlsl:3573-3575,4012: water reflects over what passes it.
	void ApplyIndirect(Film a_film, float3 a_viewDirection, inout float3 a_diffuse, inout float3 a_specular)
	{
		[branch] if (a_film.gloss > 0.0)
		{
			const float3 water = WetnessEffects::ApplySurfaceWetnessIndirectLobeWeights(a_diffuse, a_specular, State(a_film), a_viewDirection);
			a_specular += water;
		}
	}
}
#endif
