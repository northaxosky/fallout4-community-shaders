#ifndef FO4_HAIR_SPECULAR_CONSUMER_HLSLI
#define FO4_HAIR_SPECULAR_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#ifdef CS_HAIR
#	include "FO4/HairSpecular/Lighting.hlsli"
#	include "FO4/HairSpecular/Prepass.hlsli"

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

#	define FO4_HAIR_DECODE(hair, pixelPosition, material) \
		FO4Hair::Surface hair = FO4Hair::Decode(pixelPosition, material)
// A local light's lobes, before its native attenuation and cookie.
#	define FO4_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular) \
		[branch] if (hair.active)                                                                                         \
		{                                                                                                                 \
			diffuse = 0.0;                                                                                                \
			specular = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular, 0.0);  \
		}
// FO4: hair light goes to specular; the composite tints diffuse by albedo.
#	define FO4_HAIR_OUTPUT(hair, output, scale, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                                        \
		[branch] if (hair.active)                                                                                                                             \
		{                                                                                                                                                     \
			output.diffuse.xyz = FO4_HAIR_PASS_AMBIENT / 3.0;                                                                                                 \
			output.specular.xyz = 0.0;                                                                                                                        \
			const float3 hairScale = (scale) * FO4_HAIR_SUN_TRANSMISSION * FO4_HAIR_SUN_CAUSTICS;                                                             \
			[branch] if (any(hairScale != 0.0))                                                                                                               \
				output.specular.xyz = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular, FO4_HAIR_DISK) * hairScale; \
		}
// Upstream takes ambient at the facing normal, weighted by the lobes.
#	define FO4_HAIR_AMBIENT(hair, ambient, pixelPosition, viewPosition, gradient)                        \
		[branch] if (hair.active)                                                                         \
		{                                                                                                 \
			const float3 hairAmbientNormal = FO4Hair::AmbientNormal(hair.tangent, viewPosition);          \
			FO4_AMBIENT_SKYLIGHTING_SET(pixelPosition, viewPosition, hairAmbientNormal);                  \
			ambient = FO4Ambient::Diffuse(gradient(hairAmbientNormal), hairAmbientNormal, viewPosition) * \
			          FO4Hair::IndirectThroughput(hair, viewPosition);                                    \
		}
// Upstream gives Marschner hair no indirect specular.
#	define FO4_HAIR_NO_REFLECTION(materialClass, reflectionScale) \
		[branch] if (FO4Hair::IsPixel(materialClass)) reflectionScale = 0.0
// Upstream's diffuse target holds hair light, so SSGI occludes it there.
#	define FO4_HAIR_COMPOSE_DIFFUSE(pixelPosition, viewPosition, albedo, diffuse, specular) \
		{                                                                                    \
			const FO4Hair::Surface hair = FO4Hair::Load(pixelPosition);                      \
			[branch] if (hair.active)                                                        \
			{                                                                                \
				albedo = FO4Hair::IndirectAlbedo(hair, viewPosition);                        \
				diffuse += specular;                                                         \
				specular = 0.0;                                                              \
			}                                                                                \
		}
#	define FO4_HAIR_CHARACTER_LIGHT(pixelPosition, color)              \
		{                                                               \
			const FO4Hair::Surface hair = FO4Hair::Load(pixelPosition); \
			[branch] if (hair.active)                                   \
				color *= FO4Hair::BaseColorThroughput(hair);            \
		}
#	define FO4_HAIR_ORIENT_STRAND(direction, normal, uv, sampler) direction = FO4Hair::OrientStrand(direction, normal, uv, sampler)
#	define FO4_HAIR_UNMASKED_STRAND(mask) mask = FO4Hair::StrandMask(mask)
#else
#	define FO4_HAIR_COMPOSE_DIFFUSE(pixelPosition, viewPosition, albedo, diffuse, specular)
#	define FO4_HAIR_CHARACTER_LIGHT(pixelPosition, color)
#	define FO4_HAIR_AMBIENT(hair, ambient, pixelPosition, viewPosition, gradient)
#	define FO4_HAIR_NO_REFLECTION(materialClass, reflectionScale)
#	define FO4_HAIR_ORIENT_STRAND(direction, normal, uv, sampler)
#	define FO4_HAIR_UNMASKED_STRAND(mask)
#	define FO4_HAIR_DECODE(hair, pixelPosition, material)
#	define FO4_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_HAIR_OUTPUT(hair, output, scale, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#endif
#endif
