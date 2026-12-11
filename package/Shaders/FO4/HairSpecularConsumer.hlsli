#ifndef FO4_HAIR_SPECULAR_CONSUMER_HLSLI
#define FO4_HAIR_SPECULAR_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#ifdef CS_HAIR
#	include "FO4/HairSpecular/Lighting.hlsli"

#	ifdef SPECULAR
#		define FO4_HAIR_SPECULAR true
#	else
#		define FO4_HAIR_SPECULAR false
#	endif
#	ifdef DIRECTIONAL
#		define FO4_HAIR_DISK LightDisk::DirectionalSource()
#	else
#		define FO4_HAIR_DISK 0.0
#	endif
#	ifdef AMBIENT
#		define FO4_HAIR_PASS_AMBIENT ambientDiffuse
#	else
#		define FO4_HAIR_PASS_AMBIENT 0.0
#	endif
// Sun factors outside the pass shadow; each names the DFLight local it reads.
#	if defined(DIRECTIONAL) && defined(SCREEN_SPACE_SHADOWS) && !defined(SHADOW_ONLY)
#		define FO4_HAIR_SUN_TRANSMISSION transmissionContactShadow
#	else
#		define FO4_HAIR_SUN_TRANSMISSION 1.0
#	endif
#	if defined(DIRECTIONAL) && defined(WATER_EFFECTS) && !defined(SHADOW_ONLY)
#		define FO4_HAIR_SUN_CAUSTICS causticsMult
#	else
#		define FO4_HAIR_SUN_CAUSTICS 1.0
#	endif
// FO4: the unshadowed sun applies its light-wide factors one by one.
#	if defined(BSDFLIGHT_PS_UNSHADOWED) && defined(DIRECTIONAL)
#		ifdef FO4_WORLD_SHADOW
#			define FO4_HAIR_UNSHADOWED_WORLD worldShadowMult
#		else
#			define FO4_HAIR_UNSHADOWED_WORLD 1.0
#		endif
#		ifdef EXTENDED_MATERIALS
#			define FO4_HAIR_UNSHADOWED_PARALLAX parallaxShadowMult
#		else
#			define FO4_HAIR_UNSHADOWED_PARALLAX 1.0
#		endif
#		define FO4_HAIR_UNSHADOWED_SCALE (FO4_HAIR_UNSHADOWED_WORLD * FO4_HAIR_UNSHADOWED_PARALLAX)
#	elif defined(BSDFLIGHT_PS_UNSHADOWED)
#		define FO4_HAIR_UNSHADOWED_SCALE attenuation
#	endif

#	define FO4_HAIR_DECODE(hair, pixelPosition, material, normalView) \
		FO4Hair::Surface hair = FO4Hair::Decode(pixelPosition, material, normalView)
// A local light's lobes, before its native attenuation and cookie.
#	define FO4_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular) \
		[branch] if (hair.active)                                                                                         \
		{                                                                                                                 \
			diffuse = 0.0;                                                                                                \
			specular = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular, 0.0);  \
		}
// FO4: hair light goes to specular; the composite tints diffuse by albedo.
#	define FO4_HAIR_OUTPUT(hair, output, scale, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                         \
		[branch] if (hair.active)                                                                                                              \
		{                                                                                                                                      \
			output.diffuse.xyz = FO4_HAIR_PASS_AMBIENT / 3.0;                                                                                  \
			output.specular.xyz = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular, FO4_HAIR_DISK) * \
			                      ((scale) * FO4_HAIR_SUN_TRANSMISSION * FO4_HAIR_SUN_CAUSTICS);                                               \
		}
#else
#	define FO4_HAIR_DECODE(hair, pixelPosition, material, normalView)
#	define FO4_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_HAIR_OUTPUT(hair, output, scale, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#endif
#endif
