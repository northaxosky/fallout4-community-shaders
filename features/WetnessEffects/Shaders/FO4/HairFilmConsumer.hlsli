#ifndef FO4_HAIR_FILM_CONSUMER_HLSLI
#define FO4_HAIR_FILM_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#ifdef WETNESS_EFFECTS
#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/GBufferViews.hlsli"
#	include "FO4/LightPassTerms.hlsli"
#	include "FO4/WaterFilm.hlsli"

namespace FO4HairFilm
{
	// FO4: MRT3 holds hair's strand, so MRT2.w carries its film gloss.
	FO4WaterFilm::Film Load(float2 a_pixelPosition, float a_class, float3 a_normal)
	{
		FO4WaterFilm::Film film;
		film.normal = a_normal;
		film.gloss = 0.0;
		[branch] if (SharedData::wetnessEffectsSettings.EnableWetnessEffects && FO4GBufferViews::IsHair(a_class))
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

#	define FO4_HAIR_FILM_DECODE(film, pixelPosition, materialClass, normalView) \
		const FO4WaterFilm::Film film = FO4HairFilm::Load(pixelPosition, materialClass, normalView)
#	define FO4_HAIR_FILM_AMBIENT(film, ambient, viewPosition) \
		ambient *= FO4HairFilm::AmbientThroughput(film, normalize(-(viewPosition)))
// A local light's lobes, before its native attenuation and cookie.
#	define FO4_HAIR_FILM_LIGHT(film, nativeLobes, diffuse, specular, viewPosition, lightDirection, lightColor, hasSpecular) \
		FO4HairFilm::Light(film, normalize(-(viewPosition)), lightDirection, lightColor, hasSpecular, nativeLobes, diffuse, specular)
// The light color carries the shadow; ambient passes the film separately.
#	define FO4_HAIR_FILM_OUTPUT(film, nativeLobes, output, viewPosition, lightDirection, lightColor, hasSpecular)                                                             \
		[branch] if (film.gloss > 0.0)                                                                                                                                         \
		{                                                                                                                                                                      \
			float3 filmDiffuse = output.diffuse.xyz - FO4_PASS_AMBIENT / 3.0;                                                                                                  \
			FO4HairFilm::Light(film, normalize(-(viewPosition)), lightDirection, (lightColor) * FO4_SUN_CAUSTICS, hasSpecular, nativeLobes, filmDiffuse, output.specular.xyz); \
			output.diffuse.xyz = filmDiffuse + FO4_PASS_AMBIENT / 3.0;                                                                                                         \
		}
// Adds to the base color, which Vanilla PBR's live reflection restarts from.
#	ifdef DYNAMIC_CUBEMAPS
#		define FO4_HAIR_FILM_REFLECTION(materialClass, color, pixelPosition, probeSampler) \
			color += FO4HairFilm::Reflection(pixelPosition, materialClass, probeSampler)
#	else
#		define FO4_HAIR_FILM_REFLECTION(materialClass, color, pixelPosition, probeSampler)
#	endif
#else
#	define FO4_HAIR_FILM_DECODE(film, pixelPosition, materialClass, normalView)
#	define FO4_HAIR_FILM_AMBIENT(film, ambient, viewPosition)
#	define FO4_HAIR_FILM_LIGHT(film, nativeLobes, diffuse, specular, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_HAIR_FILM_OUTPUT(film, nativeLobes, output, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_HAIR_FILM_REFLECTION(materialClass, color, pixelPosition, probeSampler)
#endif
#endif
