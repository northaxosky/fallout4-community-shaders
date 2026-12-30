#ifndef FO4_HAIR_SPECULAR_CONSUMER_HLSLI
#define FO4_HAIR_SPECULAR_CONSUMER_HLSLI

// Hair's own call sites; LitSurface.hlsli holds the light passes.
#ifdef CS_HAIR
#	include "FO4/HairSpecular/Lighting.hlsli"
#	include "FO4/HairSpecular/Prepass.hlsli"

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
#	define FO4_HAIR_ORIENT_STRAND(direction, normal, uv, sampler) direction = FO4Hair::OrientStrand(direction, normal, uv, sampler)
#	define FO4_HAIR_UNMASKED_STRAND(mask) mask = FO4Hair::StrandMask(mask)
#else
#	define FO4_HAIR_COMPOSE_DIFFUSE(pixelPosition, viewPosition, albedo, diffuse, specular)
#	define FO4_HAIR_ORIENT_STRAND(direction, normal, uv, sampler)
#	define FO4_HAIR_UNMASKED_STRAND(mask)
#endif
#endif
