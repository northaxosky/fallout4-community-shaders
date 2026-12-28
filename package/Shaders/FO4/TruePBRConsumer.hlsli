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

#	define FO4_TRUE_PBR_DECODE(surface, pixelPosition, material, normalView, viewPosition) \
		FO4TruePBR::Surface surface = FO4TruePBR::DecodeLit(pixelPosition, material, normalView, normalize(-(viewPosition)))
// Lighting.hlsl:3608-3638: the lobe's ambient and what passes the sheet.
#	define FO4_TRUE_PBR_AMBIENT(surface, ambient, pixelPosition, normalView, viewPosition)                                                                  \
		[branch] if (surface.active)                                                                                                                         \
		{                                                                                                                                                    \
			ambient *= surface.lobes.diffuse;                                                                                                                \
			[branch] if (surface.thinNormals)                                                                                                                \
				ambient += FO4Ambient::Transmitted(pixelPosition, viewPosition, normalView, surface.lobes.frontTransmission, surface.lobes.backTransmission, \
					surface.foliageOpacity);                                                                                                                 \
		}
#	define FO4_TRUE_PBR_EXPORT_INDIRECT(normalView, albedo, skyOpacity, pixelPosition, viewPosition) \
		FO4TruePBR::ExportIndirect(pixelPosition, normalize(-(viewPosition)), normalView, albedo, skyOpacity)
// Once per pixel, ahead of its lights.
#	define FO4_TRUE_PBR_PREPARE(surface, normalView, viewDirection) \
		[branch] if (surface.active) FO4TruePBR::Prepare(surface, normalView, viewDirection)
#	define FO4_TRUE_PBR_DIRECT(surface, normalView, viewDirection, lightDirection, lightColor, hasSpecular, diffuse, specular) \
		[branch] if (surface.active) FO4TruePBR::DirectLight(surface, normalView, viewDirection, lightDirection, lightColor, FO4_PASS_FACE_SHADOW, 1.0, 1.0, hasSpecular, diffuse, specular)
// Written last, past the native shadow multiply and specular gates.
#	define FO4_TRUE_PBR_OUTPUT(surface, output, normalView, viewDirection, lightDirection, lightColor, detailedShadow, softShadow, hasSpecular)         \
		[branch] if (surface.active)                                                                                                                     \
		{                                                                                                                                                \
			float3 pbrDiffuse = 0.0;                                                                                                                     \
			float3 pbrSpecular = 0.0;                                                                                                                    \
			[branch] if ((detailedShadow) != 0.0 || (softShadow) != 0.0)                                                                                 \
			{                                                                                                                                            \
				FO4TruePBR::Prepare(surface, normalView, viewDirection);                                                                                 \
				FO4TruePBR::DirectLight(surface, normalView, viewDirection, lightDirection, (lightColor) * FO4_SUN_CAUSTICS, detailedShadow, softShadow, \
					FO4_SUN_TRANSMISSION, hasSpecular, pbrDiffuse, pbrSpecular);                                                                         \
			}                                                                                                                                            \
			output.diffuse.xyz = (FO4_PASS_AMBIENT + pbrDiffuse) / 3.0;                                                                                  \
			output.specular.xyz = pbrSpecular;                                                                                                           \
		}
// Native terms and G-buffer channels the TruePBR lobes do not use.
#	define FO4_TRUE_PBR_OVERRIDE(surface, variable, value) \
		[branch] if (surface.active) variable = value
// The PBR output replaces the native BRDF, so its pixels skip it.
#	define FO4_TRUE_PBR_NATIVE_BRDF(surface) (!surface.active)
// Lighting.hlsl:2948: soft light takes the map before contact and parallax.
#	define FO4_TRUE_PBR_NATIVE_SHADOW(surface, mapShadow, shadow) (surface.active ? (mapShadow) : (shadow))
#	define FO4_TRUE_PBR_THIN_CONTACT(surface, contactShadow, position, rawDepth, lightDirection)                                                              \
		[branch] if (surface.thinNormals)                                                                                                                      \
			contactShadow = FO4ThinSurfaceContactShadow(position, rawDepth, dot(surface.faceNormal, lightDirection), FO4TruePBR::SplitsTransmission(surface)); \
		else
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
// The diffuse light targets hold PBR light with its base color applied.
#	define FO4_TRUE_PBR_LOAD_CLASS(materialClass, pixelPosition) \
		const float materialClass = FO4GBufferViews::Material.Load(int3(int2(pixelPosition), 0)).w
#	define FO4_TRUE_PBR_DIFFUSE_ALBEDO(materialClass, albedo) \
		albedo = FO4TruePBR::IsPixel(materialClass) ? 1.0 : albedo
// Native light no lobe shades still needs that base color.
#	define FO4_TRUE_PBR_TINT(pixelPosition, diffuse) \
		[branch] if (FO4TruePBR::IsPixelAt(pixelPosition)) diffuse *= FO4GBufferViews::Albedo.Load(int3(int2(pixelPosition), 0)).xyz
#	define FO4_TRUE_PBR_PIXEL(materialClass) FO4TruePBR::IsPixel(materialClass)
// Runs before SSAO; the includer adds FO4/TruePBR/Composite.hlsli.
#	ifdef DYNAMIC_CUBEMAPS
#		define FO4_TRUE_PBR_REFLECTION(materialClass, color, pixelPosition, probeSampler) \
			[branch] if (FO4TruePBR::IsPixel(materialClass)) color += FO4TruePBR::Reflection(pixelPosition, probeSampler)
#	else
#		define FO4_TRUE_PBR_REFLECTION(materialClass, color, pixelPosition, probeSampler)
#	endif
// Runs before the native term rescales the hit; only level water marches.
#	define FO4_TRUE_PBR_SCREEN_REFLECTION(materialClass, reflectionMask, hit, confidenceScale)              \
		[branch] if (FO4TruePBR::IsPixel(materialClass) && FO4GBufferViews::IsStandingWater(reflectionMask)) \
			FO4TruePBR::ScreenReflection = float4((hit).xyz, min((hit).w * (confidenceScale), 1.0) * FO4GBufferViews::PuddleCoverage(reflectionMask))
// A TruePBR pixel has no native reflection, also under a blended draw.
#	define FO4_TRUE_PBR_NO_NATIVE_REFLECTION(materialClass, reflectionScale) \
		[branch] if (FO4TruePBR::IsPixel(materialClass)) reflectionScale = 0.0
#else
#	define FO4_TRUE_PBR_SPECULAR false
#	define FO4_TRUE_PBR_PIXEL(materialClass) false
#	define FO4_TRUE_PBR_DECODE(surface, pixelPosition, material, normalView, viewPosition)
#	define FO4_TRUE_PBR_AMBIENT(surface, ambient, pixelPosition, normalView, viewPosition)
#	define FO4_TRUE_PBR_EXPORT_INDIRECT(normalView, albedo, skyOpacity, pixelPosition, viewPosition)
#	define FO4_TRUE_PBR_LOAD_CLASS(materialClass, pixelPosition)
#	define FO4_TRUE_PBR_DIFFUSE_ALBEDO(materialClass, albedo)
#	define FO4_TRUE_PBR_TINT(pixelPosition, diffuse)
#	define FO4_TRUE_PBR_PREPARE(surface, normalView, viewDirection)
#	define FO4_TRUE_PBR_DIRECT(surface, normalView, viewDirection, lightDirection, lightColor, hasSpecular, diffuse, specular)
#	define FO4_TRUE_PBR_OUTPUT(surface, output, normalView, viewDirection, lightDirection, lightColor, detailedShadow, softShadow, hasSpecular)
#	define FO4_TRUE_PBR_OUTPUT_UNSHADOWED(surface, output, normalView, viewDirection, lightDirection, lightColor, hasSpecular)
#	define FO4_TRUE_PBR_OVERRIDE(surface, variable, value)
#	define FO4_TRUE_PBR_NATIVE_BRDF(surface) true
#	define FO4_TRUE_PBR_NATIVE_SHADOW(surface, mapShadow, shadow) (shadow)
#	define FO4_TRUE_PBR_THIN_CONTACT(surface, contactShadow, position, rawDepth, lightDirection)
#	define FO4_TRUE_PBR_FOLIAGE_SHADOW(surface, shadow, softShadow)
#	define FO4_TRUE_PBR_REFLECTION(materialClass, color, pixelPosition, probeSampler)
#	define FO4_TRUE_PBR_SCREEN_REFLECTION(materialClass, reflectionMask, hit, confidenceScale)
#	define FO4_TRUE_PBR_NO_NATIVE_REFLECTION(materialClass, reflectionScale)
#endif
#endif
