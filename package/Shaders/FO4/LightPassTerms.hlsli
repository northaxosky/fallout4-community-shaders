#ifndef FO4_LIGHT_PASS_TERMS_HLSLI
#define FO4_LIGHT_PASS_TERMS_HLSLI

// Each names the DFLight local it reads; 1 or 0 where the pass has none.
#ifdef AMBIENT
#	define FO4_PASS_AMBIENT ambientDiffuse
#else
#	define FO4_PASS_AMBIENT 0.0
#endif
// The engine picks which local lights cast a highlight.
#ifdef SPECULAR
#	define FO4_PASS_SPECULAR true
#else
#	define FO4_PASS_SPECULAR false
#endif
// Lights flagged for contact shadows are point lights, raster or tiled.
#if defined(SCREEN_SPACE_SHADOWS) && defined(LIGHT_LIMIT_FIX) && (defined(POINTOMNI) || defined(DFTILEDLIGHTING_VARIANT))
#	define FO4_LOCAL_CONTACT
#	define FO4_PASS_FACE_SHADOW localContactFace
#else
#	define FO4_PASS_FACE_SHADOW 1.0
#endif
// Upstream's local shadow also carries the cone and distance fades.
#if defined(BSDFLIGHT_PS_DEFERRED) && (defined(POINTSPOT) || defined(POINTOMNI))
#	define FO4_PASS_LOCAL_SHADOW shadowFactor
#else
#	define FO4_PASS_LOCAL_SHADOW 1.0
#endif
// Sun factors outside the pass shadow.
#if defined(DIRECTIONAL) && defined(SCREEN_SPACE_SHADOWS) && !defined(SHADOW_ONLY)
#	define FO4_SUN_TRANSMISSION transmissionContactShadow
#else
#	define FO4_SUN_TRANSMISSION 1.0
#endif
#if defined(DIRECTIONAL) && defined(WATER_EFFECTS) && !defined(SHADOW_ONLY)
#	define FO4_SUN_CAUSTICS causticsMult
#else
#	define FO4_SUN_CAUSTICS 1.0
#endif
// FO4: the unshadowed sun applies its light-wide factors one by one.
#if defined(BSDFLIGHT_PS_UNSHADOWED) && defined(DIRECTIONAL)
#	ifdef FO4_WORLD_SHADOW
#		define FO4_UNSHADOWED_WORLD worldShadowMult
#	else
#		define FO4_UNSHADOWED_WORLD 1.0
#	endif
#	ifdef EXTENDED_MATERIALS
#		define FO4_UNSHADOWED_PARALLAX parallaxShadowMult
#	else
#		define FO4_UNSHADOWED_PARALLAX 1.0
#	endif
#	ifdef SCREEN_SPACE_SHADOWS
#		define FO4_UNSHADOWED_CONTACT contactShadow.x
#	else
#		define FO4_UNSHADOWED_CONTACT 1.0
#	endif
#	define FO4_UNSHADOWED_SCALE (FO4_UNSHADOWED_WORLD * FO4_UNSHADOWED_PARALLAX)
#	define FO4_UNSHADOWED_LIGHT FO4_UNSHADOWED_WORLD
#	define FO4_UNSHADOWED_DETAILED (FO4_UNSHADOWED_PARALLAX * FO4_UNSHADOWED_CONTACT)
#	define FO4_UNSHADOWED_SOFT FO4_SOFT_SHADOW_OR(softShadow, 1.0)
#elif defined(BSDFLIGHT_PS_UNSHADOWED)
#	define FO4_UNSHADOWED_SCALE attenuation
#	define FO4_UNSHADOWED_LIGHT attenuation
#	define FO4_UNSHADOWED_DETAILED FO4_PASS_FACE_SHADOW
#	define FO4_UNSHADOWED_SOFT 1.0
#endif
#endif
