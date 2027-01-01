#ifndef FO4_EFFECT_GLASS_HLSLI
#define FO4_EFFECT_GLASS_HLSLI

// FO4: the game draws its see-through glass as reflective effects.
#if defined(VANILLA_PBR) && defined(ENVMAP) && !defined(PIPBOY_SCREEN) && !defined(WEATHER) && !defined(MULTBLEND)
#	define FO4_EFFECT_GLASS

#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/LinearSampler.hlsli"
#	include "FO4/Permutation.hlsli"
#	include "FO4/VanillaPBR.hlsli"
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
	// A thin film sends half of its light to each side.
	static const float FilmShare = 0.5;

	struct Surface
	{
		bool active;
		float3 normal;
		float3 view;
		// 0 in a hole and on a fully faded object.
		float coverage;
		float reflectance;
	};

	// main fills it; the lighting functions read it and add their highlights.
	static Surface Current = (Surface)0;
	static float3 Highlight = 0.0;

	// The draw then blends with two sources, on both sides of the split screen.
	bool IsGlassDraw()
	{
		return (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::Glass) != 0;
	}

	Surface GetSurface(float3 normal, float3 eyeVector, float opacity, float2 pixelPosition)
	{
		Surface surface;
		surface.active = IsGlassDraw() && !VanillaPBR::IsSplitStock(pixelPosition);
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
	float3 AddLight(float3 towardLight, float3 lightColor)
	{
		[branch] if (!Current.active) return lightColor;
		const float3 halfway = normalize(Current.view + towardLight);
		const float NdotL = saturate(dot(Current.normal, towardLight));
		const float NdotV = saturate(dot(Current.normal, Current.view));
		const float lobe = BRDF::D_GGX(Roughness, saturate(dot(Current.normal, halfway))) * BRDF::Vis_SmithJointApprox(Roughness, NdotV, NdotL) *
		                   BRDF::F_Schlick(F0, saturate(dot(Current.view, halfway))).x;
		// FO4: light colors already carry upstream's pi.
		Highlight += lightColor * (Current.coverage * min(lobe * NdotL * Math::PI, MaxHighlight));
		return lightColor * abs(dot(Current.normal, towardLight)) * FilmShare;
	}

	// Without the live cube the painted one still needs the scene's light.
	float3 GetReflection(float3 authored, float3 light)
	{
#	if defined(DYNAMIC_CUBEMAPS)
		[branch] if (FO4SharedData::VanillaPBRLiveEnvironment != 0) return DynamicCubemaps::SharpReflectionsTexture.SampleLevel(LinearSampler, reflect(-Current.view, Current.normal), 1.0);
#	endif
		return authored * light;
	}

	/** @param blocked Share of the background each channel loses. */
	float3 Compose(float3 albedo, float3 body, float opacity, float3 reflection, float3 fogColor, float fog, out float3 blocked)
	{
		const float transmittance = 1.0 - Current.reflectance;
		float film = opacity;
#	if defined(ADDBLEND)
		blocked = 0.0;
#	else
		// A bright film is grime and hides the view; a dark one only tints it.
		film *= saturate(Color::RGBToLuminance(albedo) / 0.18);
		const float3 tint = (albedo + 0.01) / (max(albedo.x, max(albedo.y, albedo.z)) + 0.01);
		blocked = 1.0 - lerp(1.0, tint, opacity) * (1.0 - film) * transmittance;
#	endif
		const float3 radiance = body * film * transmittance + reflection * Current.reflectance + Highlight;
		return radiance * (1.0 - fog) + fogColor * blocked * fog;
	}

	/** @return The game's own blend, written as two sources. */
	float3 ComposeStock(float4 color, out float3 blocked)
	{
#	if defined(ADDBLEND)
		blocked = 0.0;
#	else
		blocked = color.w;
#	endif
		return color.xyz * color.w;
	}
}
#endif
#endif
