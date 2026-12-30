#ifndef FO4_HAIR_SPECULAR_CONSUMER_HLSLI
#define FO4_HAIR_SPECULAR_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#ifdef CS_HAIR
#	include "FO4/HairSpecular/Lighting.hlsli"
#	include "FO4/HairSpecular/Prepass.hlsli"
#	include "FO4/LightPassTerms.hlsli"

#	ifdef DIRECTIONAL
#		define FO4_HAIR_DISK LightDisk::DirectionalSource()
#	else
#		define FO4_HAIR_DISK 0.0
#	endif

#	define FO4_HAIR_DECODE(hair, pixelPosition, material) \
		FO4Hair::Surface hair = FO4Hair::Decode(pixelPosition, material)
// Marschner light replaces the native lobes.
#	define FO4_HAIR_NATIVE_LOBES(hair) (!hair.active)
// A local light's lobes, before its native attenuation and cookie.
#	define FO4_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                       \
		[branch] if (hair.active)                                                                                                               \
		{                                                                                                                                       \
			diffuse = 0.0;                                                                                                                      \
			specular = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, FO4_PASS_LOCAL_SHADOW, hasSpecular, 0.0); \
		}
// Upstream tints by the detailed shadow, without terrain or clouds.
#	define FO4_HAIR_DETAILED_SHADOW(detailedShadow, shadow) const float detailedShadow = shadow
// FO4: hair light goes to specular; the composite tints diffuse by albedo.
#	define FO4_HAIR_OUTPUT(hair, output, scale, detailedShadow, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)                                        \
		[branch] if (hair.active)                                                                                                                                             \
		{                                                                                                                                                                     \
			output.diffuse.xyz = FO4_PASS_AMBIENT / 3.0;                                                                                                                      \
			output.specular.xyz = 0.0;                                                                                                                                        \
			const float3 hairScale = (scale) * FO4_SUN_TRANSMISSION * FO4_SUN_CAUSTICS;                                                                                       \
			[branch] if (any(hairScale != 0.0))                                                                                                                               \
				output.specular.xyz = FO4Hair::Direct(hair, pixelPosition, viewPosition, lightDirection, lightColor, detailedShadow, hasSpecular, FO4_HAIR_DISK) * hairScale; \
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
#	define FO4_HAIR_NATIVE_LOBES(hair) true
#	define FO4_HAIR_LIGHT(hair, diffuse, specular, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#	define FO4_HAIR_DETAILED_SHADOW(detailedShadow, shadow)
#	define FO4_HAIR_OUTPUT(hair, output, scale, detailedShadow, pixelPosition, viewPosition, lightDirection, lightColor, hasSpecular)
#endif
#endif
