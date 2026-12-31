#ifndef FO4_LIT_SURFACE_HLSLI
#define FO4_LIT_SURFACE_HLSLI

// Each layer adds its part to the one surface a call site names.
#include "FO4/GBufferViews.hlsli"
#include "FO4/LightPassTerms.hlsli"

#ifdef DIRECTIONAL
#	define FO4_LIT_DISK LightDisk::DirectionalSource()
#else
#	define FO4_LIT_DISK 0.0
#endif

// Hair: Marschner light replaces the native lobes.
#ifdef CS_HAIR
#	include "FO4/HairSpecular/Lighting.hlsli"
#	define FO4_LIT_HAIR_DECODE(hair, pixelPosition, material) \
		FO4Hair::Surface hair = FO4Hair::Decode(pixelPosition, material)
#	define FO4_LIT_NATIVE_LOBES(hair) (!hair.active)
// Upstream takes ambient at the facing normal, weighted by the lobes.
#	define FO4_LIT_HAIR_AMBIENT(hair, ambient, pixelPosition, viewPosition, gradient)                    \
		[branch] if (hair.active)                                                                         \
		{                                                                                                 \
			const float3 hairAmbientNormal = FO4Hair::AmbientNormal(hair.tangent, viewPosition);          \
			FO4_AMBIENT_SKYLIGHTING_SET(pixelPosition, viewPosition, hairAmbientNormal);                  \
			ambient = FO4Ambient::Diffuse(gradient(hairAmbientNormal), hairAmbientNormal, viewPosition) * \
			          FO4Hair::IndirectThroughput(hair, viewPosition);                                    \
		}
#	define FO4_LIT_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                   \
		[branch] if (hair.active)                                                                                                               \
		{                                                                                                                                       \
			diffuse = 0.0;                                                                                                                      \
			specular = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, FO4_PASS_LOCAL_SHADOW, hasSpecular, 0.0); \
		}
// Upstream tints by the detailed shadow, without terrain or clouds.
#	define FO4_LIT_HAIR_SHADOW(hairShadow, shadow) const float hairShadow = shadow
// FO4: hair light goes to specular; the composite tints diffuse by albedo.
#	define FO4_LIT_HAIR_OUTPUT(hair, output, scale, hairShadow, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                                   \
		[branch] if (hair.active)                                                                                                                                        \
		{                                                                                                                                                                \
			output.diffuse.xyz = FO4_PASS_AMBIENT / 3.0;                                                                                                                 \
			output.specular.xyz = 0.0;                                                                                                                                   \
			const float3 hairScale = (scale) * FO4_SUN_TRANSMISSION * FO4_SUN_CAUSTICS;                                                                                  \
			[branch] if (any(hairScale != 0.0))                                                                                                                          \
				output.specular.xyz = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, hairShadow, hasSpecular, FO4_LIT_DISK) * hairScale; \
		}
// Upstream gives Marschner hair no indirect specular.
#	define FO4_LIT_HAIR_NO_NATIVE_REFLECTION(materialClass, reflectionScale) \
		[branch] if (FO4Hair::IsPixel(materialClass)) reflectionScale = 0.0
#	define FO4_LIT_CHARACTER_LIGHT(pixelPosition, color)               \
		{                                                               \
			const FO4Hair::Surface hair = FO4Hair::Load(pixelPosition); \
			[branch] if (hair.active)                                   \
				color *= FO4Hair::BaseColorThroughput(hair);            \
		}
#else
#	define FO4_LIT_HAIR_DECODE(hair, pixelPosition, material)
#	define FO4_LIT_NATIVE_LOBES(hair) true
#	define FO4_LIT_HAIR_AMBIENT(hair, ambient, pixelPosition, viewPosition, gradient)
#	define FO4_LIT_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_LIT_HAIR_SHADOW(hairShadow, shadow)
#	define FO4_LIT_HAIR_OUTPUT(hair, output, scale, hairShadow, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_LIT_HAIR_NO_NATIVE_REFLECTION(materialClass, reflectionScale)
#	define FO4_LIT_CHARACTER_LIGHT(pixelPosition, color)
#endif

// Skin: its lobes replace the native ones, back light and edge terms included.
#ifdef CS_SKIN
#	include "FO4/Skin/Lighting.hlsli"
#	define FO4_LIT_SKIN_DECODE(skin, pixelPosition, material, normalView, viewPosition) \
		const FO4Skin::Surface skin = FO4Skin::Decode(pixelPosition, material, normalView, normalize(-(viewPosition)))
#	define FO4_LIT_SKIN_AMBIENT(skin, ambient, viewPosition) \
		[branch] if (skin.active) ambient *= FO4Skin::AmbientThroughput(skin, normalize(-(viewPosition)))
#	define FO4_LIT_SKIN_LIGHT(skin, diffuse, specular, viewPosition, lightDirection, lightColor, hasSpecular) \
		[branch] if (skin.active) FO4Skin::Direct(skin, normalize(-(viewPosition)), lightDirection, lightColor, FO4_PASS_LOCAL_SHADOW, hasSpecular, 0.0, diffuse, specular)
#	define FO4_LIT_SKIN_OUTPUT(skin, output, viewPosition, lightDirection, shadowedLight, softShadow, hasSpecular)                                                                                                         \
		[branch] if (skin.active)                                                                                                                                                                                           \
		{                                                                                                                                                                                                                   \
			FO4Skin::Direct(skin, normalize(-(viewPosition)), lightDirection, (shadowedLight) * FO4_SUN_CAUSTICS, (softShadow) * FO4_SUN_TRANSMISSION, hasSpecular, FO4_LIT_DISK, output.diffuse.xyz, output.specular.xyz); \
			output.diffuse.xyz = (output.diffuse.xyz + FO4_PASS_AMBIENT) / 3.0;                                                                                                                                             \
		}
#	define FO4_LIT_SKIN_NO_NATIVE_REFLECTION(materialClass, reflectionScale) \
		[branch] if (FO4GBufferViews::UsesSkinModel(materialClass)) reflectionScale = 0.0
// The native ambient highlight; its reflection replaces it.
#	define FO4_LIT_SKIN_NO_AMBIENT_SPECULAR(skin, intensity) \
		[branch] if (skin.active) intensity = 0.0
// Skin receives local contact shadows; hair does not.
#	define FO4_LIT_FACE_SHADOWED(light) ((light) * FO4_PASS_FACE_SHADOW)
#else
#	define FO4_LIT_SKIN_DECODE(skin, pixelPosition, material, normalView, viewPosition)
#	define FO4_LIT_SKIN_AMBIENT(skin, ambient, viewPosition)
#	define FO4_LIT_SKIN_LIGHT(skin, diffuse, specular, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_LIT_SKIN_OUTPUT(skin, output, viewPosition, lightDirection, shadowedLight, softShadow, hasSpecular)
#	define FO4_LIT_SKIN_NO_NATIVE_REFLECTION(materialClass, reflectionScale)
#	define FO4_LIT_SKIN_NO_AMBIENT_SPECULAR(skin, intensity)
#	define FO4_LIT_FACE_SHADOWED(light) light
#endif

// Water film: covers the lobes below it, so it comes last.
#ifdef WETNESS_EFFECTS
#	include "FO4/StoredFilm.hlsli"
#	define FO4_LIT_FILM_DECODE(film, pixelPosition, materialClass, normalView) \
		const FO4WaterFilm::Film film = FO4StoredFilm::Load(pixelPosition, materialClass, normalView)
#	define FO4_LIT_FILM_AMBIENT(film, ambient, viewPosition) \
		ambient *= FO4StoredFilm::AmbientThroughput(film, normalize(-(viewPosition)))
#	define FO4_LIT_FILM_LIGHT(film, nativeLobes, diffuse, specular, viewPosition, lightDirection, lightColor, hasSpecular) \
		FO4StoredFilm::Light(film, normalize(-(viewPosition)), lightDirection, lightColor, hasSpecular, nativeLobes, diffuse, specular)
// Ambient passes the film separately.
#	define FO4_LIT_FILM_OUTPUT(film, nativeLobes, output, viewPosition, lightDirection, shadowedLight, hasSpecular)                                                                \
		[branch] if (film.gloss > 0.0)                                                                                                                                              \
		{                                                                                                                                                                           \
			float3 filmDiffuse = output.diffuse.xyz - FO4_PASS_AMBIENT / 3.0;                                                                                                       \
			FO4StoredFilm::Light(film, normalize(-(viewPosition)), lightDirection, (shadowedLight) * FO4_SUN_CAUSTICS, hasSpecular, nativeLobes, filmDiffuse, output.specular.xyz); \
			output.diffuse.xyz = filmDiffuse + FO4_PASS_AMBIENT / 3.0;                                                                                                              \
		}
#else
#	define FO4_LIT_FILM_DECODE(film, pixelPosition, materialClass, normalView)
#	define FO4_LIT_FILM_AMBIENT(film, ambient, viewPosition)
#	define FO4_LIT_FILM_LIGHT(film, nativeLobes, diffuse, specular, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_LIT_FILM_OUTPUT(film, nativeLobes, output, viewPosition, lightDirection, shadowedLight, hasSpecular)
#endif

// The call sites. material is MRT3 as stored.
#define FO4_LIT_DECODE(lit, pixelPosition, material, normalView, viewPosition)         \
	FO4_LIT_HAIR_DECODE(lit##Hair, pixelPosition, material);                           \
	FO4_LIT_SKIN_DECODE(lit##Skin, pixelPosition, material, normalView, viewPosition); \
	FO4_LIT_FILM_DECODE(lit##Film, pixelPosition, material.w, normalView)
#define FO4_LIT_AMBIENT(lit, ambient, pixelPosition, viewPosition, gradient)         \
	FO4_LIT_HAIR_AMBIENT(lit##Hair, ambient, pixelPosition, viewPosition, gradient); \
	FO4_LIT_SKIN_AMBIENT(lit##Skin, ambient, viewPosition);                          \
	FO4_LIT_FILM_AMBIENT(lit##Film, ambient, viewPosition)
// intensity scales the native ambient specular.
#define FO4_LIT_NO_AMBIENT_SPECULAR(lit, intensity) \
	FO4_LIT_SKIN_NO_AMBIENT_SPECULAR(lit##Skin, intensity)
// A local light's lobes, before its native attenuation and cookie.
#define FO4_LIT_LIGHT(lit, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                 \
	FO4_LIT_HAIR_LIGHT(lit##Hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular);         \
	FO4_LIT_SKIN_LIGHT(lit##Skin, diffuse, specular, viewPosition, lightDirection, FO4_LIT_FACE_SHADOWED(lightColor), hasSpecular); \
	FO4_LIT_FILM_LIGHT(lit##Film, FO4_LIT_NATIVE_LOBES(lit##Hair), diffuse, specular, viewPosition, lightDirection, FO4_LIT_FACE_SHADOWED(lightColor), hasSpecular)
// Written last. shadowedLight holds every pass shadow; hair scales its own.
// softShadow is what skin transmission takes on top, as upstream.
#define FO4_LIT_OUTPUT(lit, output, shadowedLight, softShadow, hairScale, hairShadow, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular) \
	FO4_LIT_HAIR_OUTPUT(lit##Hair, output, hairScale, hairShadow, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular);                    \
	FO4_LIT_SKIN_OUTPUT(lit##Skin, output, viewPosition, lightDirection, shadowedLight, softShadow, hasSpecular);                                           \
	FO4_LIT_FILM_OUTPUT(lit##Film, FO4_LIT_NATIVE_LOBES(lit##Hair), output, viewPosition, lightDirection, shadowedLight, hasSpecular)
#define FO4_LIT_NO_NATIVE_REFLECTION(materialClass, reflectionScale)   \
	FO4_LIT_HAIR_NO_NATIVE_REFLECTION(materialClass, reflectionScale); \
	FO4_LIT_SKIN_NO_NATIVE_REFLECTION(materialClass, reflectionScale)
// Adds to the base color, which Vanilla PBR's live reflection restarts from.
#if (defined(CS_SKIN) || defined(WETNESS_EFFECTS)) && defined(DYNAMIC_CUBEMAPS)
#	define FO4_LIT_REFLECTS
#	define FO4_LIT_REFLECTION(materialClass, color, pixelPosition, probeSampler) \
		color += FO4Lit::Reflection(pixelPosition, materialClass, probeSampler)
#else
#	define FO4_LIT_REFLECTION(materialClass, color, pixelPosition, probeSampler)
#endif
#endif
