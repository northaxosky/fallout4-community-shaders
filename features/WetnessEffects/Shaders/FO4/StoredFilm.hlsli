#ifndef FO4_STORED_FILM_HLSLI
#define FO4_STORED_FILM_HLSLI

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "FO4/WaterFilm.hlsli"

// The water film the prepass keeps apart from the surface below it.
namespace FO4StoredFilm
{
	// FO4: MRT3 holds the surface below, so MRT2.w carries the film gloss.
	FO4WaterFilm::Film Load(float2 a_pixelPosition, float a_class, float3 a_normal)
	{
		FO4WaterFilm::Film film;
		film.normal = a_normal;
		film.gloss = 0.0;
		[branch] if (SharedData::wetnessEffectsSettings.EnableWetnessEffects && FO4GBufferViews::HoldsFilm(a_class))
			film.gloss = FO4GBufferViews::Environment.Load(int3(int2(a_pixelPosition), 0)).w;
		return film;
	}

	// FO4: x pi matches legacy Lambert, as on TruePBR.
	void Light(FO4WaterFilm::Film a_film, float3 a_viewDirection, float3 a_lightDirection, float3 a_lightColor, bool a_hasSpecular, bool a_nativeLobes, inout float3 a_diffuse, inout float3 a_specular)
	{
		// Upstream keeps Marschner light in transmission, past the water.
		const float3 transmitted = a_nativeLobes ? 0.0 : a_specular;
		a_specular -= transmitted;
		FO4WaterFilm::ApplyDirect(a_film, a_viewDirection, a_lightDirection, a_hasSpecular ? a_lightColor * Math::PI : 0.0, a_diffuse, a_specular);
		a_specular += transmitted;
	}

	float3 AmbientThroughput(FO4WaterFilm::Film a_film, float3 a_viewDirection)
	{
		float3 throughput = 1.0;
		float3 reflectance = 0.0;
		FO4WaterFilm::ApplyIndirect(a_film, a_viewDirection, throughput, reflectance);
		return throughput;
	}
}
#endif
