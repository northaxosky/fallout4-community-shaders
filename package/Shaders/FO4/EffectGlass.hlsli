#ifndef FO4_EFFECT_GLASS_HLSLI
#define FO4_EFFECT_GLASS_HLSLI

// FO4: the game draws its see-through glass as reflective effects.
#if defined(VANILLA_PBR) && defined(ENVMAP) && !defined(PIPBOY_SCREEN) && !defined(WEATHER) && !defined(MULTBLEND)
#	define FO4_EFFECT_GLASS
// The lighting functions take the glass; other variants keep their tokens.
#	define FO4_EFFECT_GLASS_PARAMS , FO4EffectGlass::Surface glass, inout float3 highlight
#	define FO4_EFFECT_GLASS_ARGS , glass, highlight

#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/LinearSampler.hlsli"
#	include "FO4/Permutation.hlsli"
#	if defined(DYNAMIC_CUBEMAPS)
#		include "FO4/DynamicCubemaps/Composite.hlsli"
#	endif

#	include "Common/BRDF.hlsli"
#	include "Common/Color.hlsli"

namespace FO4EffectGlass
{
	// Reflectance of window glass seen straight on.
	static const float F0 = 0.04;
	static const float Roughness = 0.12;
	// FO4: the game's own highlights stop at 15 times the light.
	static const float MaxHighlight = 15.0;

	struct Surface
	{
		bool active;
		float3 normal;
		float3 view;
		// 0 in a hole and on a fully faded object.
		float coverage;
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
		// Filtered cutout edges fade within the first 1/16 of opacity.
		surface.coverage = surface.active ? saturate(opacity * 16.0) : 0.0;
		// A pane reflects at its front and its back.
		surface.reflectance = surface.coverage * 2.0 * single / (1.0 + single);
		return surface;
	}

	/** @return Light the film on the glass takes. */
	float3 AddLight(Surface surface, float3 towardLight, float3 lightColor, inout float3 highlight)
	{
		const float3 halfway = normalize(surface.view + towardLight);
		const float NdotL = saturate(dot(surface.normal, towardLight));
		const float NdotV = saturate(dot(surface.normal, surface.view));
		const float lobe = BRDF::D_GGX(Roughness, saturate(dot(surface.normal, halfway))) * BRDF::Vis_SmithJointApprox(Roughness, NdotV, NdotL) *
		                   BRDF::F_Schlick(F0, saturate(dot(surface.view, halfway))).x;
		// FO4: light colors already carry upstream's pi.
		highlight += lightColor * (surface.coverage * min(lobe * NdotL * Math::PI, MaxHighlight));
		// A thin film sends half of its light to each side.
		return lightColor * abs(dot(surface.normal, towardLight)) * 0.5;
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
	float3 Compose(Surface surface, float3 albedo, float3 body, float opacity, float3 reflection, float3 highlight, float3 fogColor, float fog, out float3 blocked)
	{
		const float transmittance = 1.0 - surface.reflectance;
		float film = opacity;
#	if defined(ADDBLEND)
		blocked = 0.0;
#	else
		// A bright film is grime and hides the view; a dark one only tints it.
		film *= saturate(Color::RGBToLuminance(albedo) / 0.18);
		const float3 tint = (albedo + 0.01) / (max(albedo.x, max(albedo.y, albedo.z)) + 0.01);
		blocked = 1.0 - lerp(1.0, tint, opacity) * (1.0 - film) * transmittance;
#	endif
		const float3 radiance = body * film * transmittance + reflection * surface.reflectance + highlight;
		return radiance * (1.0 - fog) + fogColor * blocked * fog;
	}
}
#else
#	define FO4_EFFECT_GLASS_PARAMS
#	define FO4_EFFECT_GLASS_ARGS
#endif
#endif
