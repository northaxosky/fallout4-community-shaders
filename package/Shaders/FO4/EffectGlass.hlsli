#ifndef FO4_EFFECT_GLASS_HLSLI
#define FO4_EFFECT_GLASS_HLSLI

// FO4: the game draws its see-through glass as reflective effects.
#if defined(VANILLA_PBR) && defined(ENVMAP) && !defined(PIPBOY_SCREEN) && !defined(WEATHER) && !defined(MULTBLEND)
#	define FO4_EFFECT_GLASS

#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/LinearSampler.hlsli"
#	include "FO4/Permutation.hlsli"
#	if defined(DYNAMIC_CUBEMAPS)
#		include "FO4/DynamicCubemaps/Composite.hlsli"
#	endif

#	include "Common/BRDF.hlsli"

namespace FO4EffectGlass
{
	// Reflectance of window glass seen straight on.
	static const float F0 = 0.04;

	struct Surface
	{
		bool active;
		float3 normal;
		float3 view;
		// 0 in a hole and on a fully faded object.
		float reflectance;
	};

	Surface GetSurface(float3 normal, float3 eyeVector, float opacity)
	{
		Surface surface;
		surface.active = (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::Glass) != 0;
		surface.view = normalize(eyeVector);
		// Both faces reflect, so the normal turns to the viewer.
		surface.normal = dot(normal, surface.view) < 0.0 ? -normal : normal;
		const float single = BRDF::F_Schlick(F0, saturate(dot(surface.normal, surface.view))).x;
		// A pane reflects at its front and its back.
		surface.reflectance = 2.0 * single / (1.0 + single);
		// Filtered cutout edges fade within the first 1/16 of opacity.
		surface.reflectance *= surface.active ? saturate(opacity * 16.0) : 0.0;
		return surface;
	}

	// Without the live cube the painted one still needs the scene's light.
	float3 GetReflection(Surface surface, float3 authored, float3 light)
	{
#	if defined(DYNAMIC_CUBEMAPS)
		[branch] if (FO4SharedData::VanillaPBRLiveEnvironment != 0) return DynamicCubemaps::SharpReflectionsTexture.SampleLevel(LinearSampler, reflect(-surface.view, surface.normal), 1.0);
#	endif
		return authored * light;
	}

	/** @param blocked Share of the background each channel loses. */
	float3 Compose(Surface surface, float3 body, float film, float3 reflection, float3 fogColor, float fog, out float3 blocked)
	{
		const float transmittance = 1.0 - surface.reflectance;
#	if defined(ADDBLEND)
		blocked = 0.0;
#	else
		blocked = 1.0 - (1.0 - film) * transmittance;
#	endif
		const float3 radiance = body * film * transmittance + reflection * surface.reflectance;
		return radiance * (1.0 - fog) + fogColor * blocked * fog;
	}
}
#endif
#endif
