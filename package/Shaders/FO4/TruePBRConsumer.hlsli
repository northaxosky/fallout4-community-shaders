#ifndef FO4_TRUE_PBR_CONSUMER_HLSLI
#define FO4_TRUE_PBR_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#ifdef FO4_TRUE_PBR
#	include "FO4/LightPassTerms.hlsli"
#	include "FO4/TruePBR/Lighting.hlsli"

#	ifdef SPECULAR
#		define FO4_TRUE_PBR_SPECULAR true
#	else
#		define FO4_TRUE_PBR_SPECULAR false
#	endif

#	define FO4_TRUE_PBR_DECODE(surface, pixelPosition, material) \
		FO4TruePBR::Surface surface = FO4TruePBR::Decode(pixelPosition, material)
#	define FO4_TRUE_PBR_AMBIENT(surface, normalView, viewDirection, ambient) \
		[branch] if (surface.active) ambient *= FO4TruePBR::IndirectDiffuseThroughput(surface, normalView, viewDirection)
// Upstream's skylighting takes the exported indirect albedo.
#	define FO4_TRUE_PBR_EXPORTED_ALBEDO(albedo, skyOpacity, pixelPosition, normalView, viewPosition) \
		albedo = FO4TruePBR::ExportedAlbedo(pixelPosition, normalView, normalize(-(viewPosition)), albedo, skyOpacity)
// SSGI's normal faces the viewer; the light passes took ambient at this one.
#	define FO4_TRUE_PBR_LIT_NORMAL(normalView, pixelPosition) \
		normalView = FO4TruePBR::LitNormal(pixelPosition, normalView)
// Upstream's diffuse color holds hair light, so SSGI occludes it there.
#	define FO4_TRUE_PBR_COMPOSE_HAIR(pixelPosition, diffuse, specular) \
		[branch] if (FO4TruePBR::IsHair(pixelPosition))                 \
		{                                                               \
			diffuse += specular;                                        \
			specular = 0.0;                                             \
		}
// Ambient of coat and fuzz where the base color is 0.
#	define FO4_TRUE_PBR_AMBIENT_OVER_BLACK(color, ambient, baseColor) \
		color += FO4TruePBR::AmbientOverBlack(ambient, baseColor)
#	define FO4_TRUE_PBR_DIRECT(surface, normalView, viewDirection, lightDirection, lightColor, hasSpecular, diffuse, specular) \
		[branch] if (surface.active) FO4TruePBR::Direct(surface, normalView, viewDirection, lightDirection, lightColor, 1.0, 1.0, 1.0, hasSpecular, diffuse, specular)
// Written last, past the native shadow multiply and specular gates.
#	define FO4_TRUE_PBR_OUTPUT(surface, output, normalView, viewDirection, lightDirection, lightColor, detailedShadow, softShadow, hasSpecular)    \
		[branch] if (surface.active)                                                                                                                \
		{                                                                                                                                           \
			float3 pbrDiffuse = 0.0;                                                                                                                \
			float3 pbrUnscaled = 0.0;                                                                                                               \
			[branch] if ((detailedShadow) != 0.0 || (softShadow) != 0.0)                                                                            \
				FO4TruePBR::Direct(surface, normalView, viewDirection, lightDirection, (lightColor) * FO4_SUN_CAUSTICS, detailedShadow, softShadow, \
					FO4_SUN_TRANSMISSION, hasSpecular, pbrDiffuse, pbrUnscaled);                                                                    \
			output.diffuse.xyz = (FO4_PASS_AMBIENT + pbrDiffuse) / 3.0;                                                                             \
			output.specular.xyz = pbrUnscaled;                                                                                                      \
		}
// Native terms and G-buffer channels the TruePBR lobes do not use.
#	define FO4_TRUE_PBR_OVERRIDE(surface, variable, value) \
		[branch] if (surface.active) variable = value
// Lighting.hlsl:2948: soft light takes the map before contact and parallax.
#	define FO4_TRUE_PBR_NATIVE_SHADOW(surface, mapShadow, shadow) (surface.active ? (mapShadow) : (shadow))
#	define FO4_TRUE_PBR_THIN_CONTACT(surface, contactShadow, position, rawDepth, lightDirection)                     \
		[branch] if (surface.thinNormals)                                                                             \
		{                                                                                                             \
			contactShadow = FO4ThinSurfaceContactShadow(position, rawDepth, dot(surface.faceNormal, lightDirection)); \
			contactShadow.y = FO4TruePBR::SplitsTransmission(surface) ? contactShadow.x : contactShadow.y;            \
		}
// Sun shadow maps darken leaves; local lights have no canopy rule.
#	ifdef DIRECTIONAL
#		define FO4_TRUE_PBR_FOLIAGE_SHADOW(surface, shadow, softShadow)                                  \
			[branch] if (surface.active)                                                                  \
			{                                                                                             \
				shadow = FO4TruePBR::FoliageSunShadow(surface, shadow, FO4_PROBE_SUN_VISIBILITY);         \
				softShadow = FO4TruePBR::FoliageSunShadow(surface, softShadow, FO4_PROBE_SUN_VISIBILITY); \
			}
#	else
#		define FO4_TRUE_PBR_FOLIAGE_SHADOW(surface, shadow, softShadow)
#	endif
// The shadow factors come from the pass; its world shadow stays in the light.
#	define FO4_TRUE_PBR_OUTPUT_UNSHADOWED(surface, output, normalView, viewDirection, lightDirection, lightColor, hasSpecular)                                          \
		{                                                                                                                                                                \
			float pbrShadow = FO4_UNSHADOWED_DETAILED;                                                                                                                   \
			float pbrSoftShadow = FO4_UNSHADOWED_SOFT;                                                                                                                   \
			FO4_TRUE_PBR_FOLIAGE_SHADOW(surface, pbrShadow, pbrSoftShadow);                                                                                              \
			FO4_TRUE_PBR_OUTPUT(surface, output, normalView, viewDirection, lightDirection, (lightColor) * FO4_UNSHADOWED_LIGHT, pbrShadow, pbrSoftShadow, hasSpecular); \
		}
// PBR light has no ceiling, so stock's open fog weight would square it.
#	define FO4_TRUE_PBR_PIXEL(pixelPosition) FO4TruePBR::IsPixelAt(pixelPosition)
// Composite stages; the includer adds FO4/TruePBR/Composite.hlsli.
#	define FO4_TRUE_PBR_RESOLVE(materialClass, result, litColor, ssao, pixelPosition, probeSampler) \
		[branch] if (FO4TruePBR::IsPixel(materialClass)) result = FO4TruePBR::Resolve(pixelPosition, litColor, ssao, probeSampler)
// Runs before the native term rescales the hit; only level water marches.
#	define FO4_TRUE_PBR_SCREEN_REFLECTION(materialClass, reflectionMask, hit, confidenceScale)              \
		[branch] if (FO4TruePBR::IsPixel(materialClass) && FO4GBufferViews::IsStandingWater(reflectionMask)) \
			FO4TruePBR::ScreenReflection = float4((hit).xyz, min((hit).w * (confidenceScale), 1.0) * FO4GBufferViews::PuddleCoverage(reflectionMask))
// A TruePBR pixel has no native reflection, also under a blended draw.
#	define FO4_TRUE_PBR_NO_NATIVE_REFLECTION(materialClass, reflectionScale) \
		[branch] if (FO4TruePBR::IsPixel(materialClass)) reflectionScale = 0.0
#else
#	define FO4_TRUE_PBR_SPECULAR false
#	define FO4_TRUE_PBR_PIXEL(pixelPosition) false
#	define FO4_TRUE_PBR_DECODE(surface, pixelPosition, material)
#	define FO4_TRUE_PBR_AMBIENT(surface, normalView, viewDirection, ambient)
#	define FO4_TRUE_PBR_EXPORTED_ALBEDO(albedo, skyOpacity, pixelPosition, normalView, viewPosition)
#	define FO4_TRUE_PBR_LIT_NORMAL(normalView, pixelPosition)
#	define FO4_TRUE_PBR_COMPOSE_HAIR(pixelPosition, diffuse, specular)
#	define FO4_TRUE_PBR_AMBIENT_OVER_BLACK(color, ambient, baseColor)
#	define FO4_TRUE_PBR_DIRECT(surface, normalView, viewDirection, lightDirection, lightColor, hasSpecular, diffuse, specular)
#	define FO4_TRUE_PBR_OUTPUT(surface, output, normalView, viewDirection, lightDirection, lightColor, detailedShadow, softShadow, hasSpecular)
#	define FO4_TRUE_PBR_OUTPUT_UNSHADOWED(surface, output, normalView, viewDirection, lightDirection, lightColor, hasSpecular)
#	define FO4_TRUE_PBR_OVERRIDE(surface, variable, value)
#	define FO4_TRUE_PBR_NATIVE_SHADOW(surface, mapShadow, shadow) (shadow)
#	define FO4_TRUE_PBR_THIN_CONTACT(surface, contactShadow, position, rawDepth, lightDirection)
#	define FO4_TRUE_PBR_FOLIAGE_SHADOW(surface, shadow, softShadow)
#	define FO4_TRUE_PBR_RESOLVE(materialClass, result, litColor, ssao, pixelPosition, probeSampler)
#	define FO4_TRUE_PBR_SCREEN_REFLECTION(materialClass, reflectionMask, hit, confidenceScale)
#	define FO4_TRUE_PBR_NO_NATIVE_REFLECTION(materialClass, reflectionScale)
#endif
#endif
