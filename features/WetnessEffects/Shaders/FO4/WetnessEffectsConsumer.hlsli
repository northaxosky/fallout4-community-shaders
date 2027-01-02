#ifndef FO4_WETNESS_EFFECTS_CONSUMER
#define FO4_WETNESS_EFFECTS_CONSUMER

#include "FO4/GBufferViews.hlsli"
#ifdef WETNESS_EFFECTS
#	include "FO4/Depth.hlsli"
#	include "Common/Color.hlsli"
#	include "Common/Random.hlsli"
#	include "FO4/WetnessRain.hlsli"
#endif
#ifdef FO4_WETNESS
#	include "FO4/ForwardPosition.hlsli"
#endif
#if defined(WETNESS_EFFECTS) || defined(FO4_TRUE_PBR)
#	include "WetnessEffects/WetnessEffects.hlsli"
#endif

namespace FO4Wetness
{
	// FO4: native wetness stays the renderer; these replace its global g per pixel.
	struct Surface
	{
		bool water;      // false keeps the native surface
		float specular;  // native wet gloss, spec, env strength and SSR bit
		float albedo;    // albedo fade
		float3 filmNormal;
		float3 waterNormal;  // upstream's, for a film with its own lobe
		float filmGloss;
		float filmSpecular;    // upstream's gloss before its roughness floor
		float darkening;       // upstream wet albedo amount
		float filmFacing;      // NdotV of the rippled film
		float filmReflection;  // water's environment lobe weight at this view angle
		float lightScale;      // MRT2.w: scales rain transition in light and composite
		bool standingWater;    // MRT2.x: puddles take the flat water march
		float puddleCoverage;  // upstream's standing-water ramp
	};

	Surface Native(float wetness)
	{
		Surface surface;
		surface.water = false;
		surface.specular = wetness;
		surface.albedo = wetness;
		surface.filmNormal = float3(0.0, 0.0, 1.0);
		surface.waterNormal = float3(0.0, 0.0, 1.0);
		surface.filmGloss = 0.0;
		surface.filmSpecular = 0.0;
		surface.darkening = 0.0;
		surface.filmFacing = 1.0;
		surface.filmReflection = 0.0;
		surface.lightScale = 1.0;
		surface.standingWater = false;
		surface.puddleCoverage = 0.0;
		return surface;
	}

#if defined(WETNESS_EFFECTS) || defined(FO4_TRUE_PBR)
	// PBR also darkens without Wetness Effects.
	float3 WetAlbedo(float3 albedo, float soaked, float porosity)
	{
		WetnessEffects::SurfaceWetnessState state = WetnessEffects::InitSurfaceWetnessState(0.0, 1.0);
		state.glossinessAlbedo = soaked;
		WetnessEffects::ApplySurfaceWetnessAlbedo(albedo, state, porosity);
		return albedo;
	}
#endif

#ifdef WETNESS_EFFECTS
	static const float FilmF0 = FO4GBufferViews::WaterF0;
	// Vanilla intensity is 5 x reflectance; VanillaPBR undoes it with 0.2.
	static const float NativeIntensity = 5.0;
	// FO4: cube brightness varies by mod; 2.5 suits vanilla and bright sets.
	static const float WaterIntensity = 2.5;
	// FO4: materials without envmap strength would push the lobe's spec to one.
	static const float MinFilmStrength = 0.5;
	// FO4: full bead normals emboss the one G-buffer normal into warts.
	static const float BeadRelief = 0.15;
	// Cloth soaks rain up, so a full film turns it to latex.
	static const float ClothWetness = 0.5;
	// One normal covers many strands; a puddle's lobe sparkles and blooms there.
	static const float HairFilmRoughness = 0.35;
	// Held items sit so close that world-sized beads look like pebbles.
	static const float HeldBeadDensity = 2.0;

	bool Enabled()
	{
		return SharedData::wetnessEffectsSettings.EnableWetnessEffects;
	}

	// Upstream's wet cubemap lobe; damp ground drinks its film, puddles keep it.
	float FilmReflection(float roughness, float NdotV)
	{
		float2 brdf = BRDF::EnvBRDF(roughness, NdotV);
		float smoothness = saturate(1.0 - roughness);
		return (FilmF0 * brdf.x + brdf.y) * smoothness * smoothness * smoothness;
	}

	// FO4: the composite multiplies this by strength, with no Fresnel.
	float CompositeWeight(float gloss, float specular)
	{
		return max(3.0 * specular * sqrt(saturate(gloss - 0.3)), 1e-2);
	}

	// Upstream gates puddles and flow at twice the occlusion.
	float Shelter(float occlusion)
	{
		return saturate(occlusion * 2.0);
	}

	// FO4: the film hands over to the native wetness of LOD at this range.
	float NearFactor(float viewDepth)
	{
		return smoothstep(4096.0 * 2.5, 0.0, viewDepth);
	}

	float FilmFacing(float3 filmNormal, float3 vertexNormal, float3 view)
	{
		return saturate(dot(AboveHorizon(filmNormal, vertexNormal, view), view));
	}

	// The film's part of the reflection of a surface that stores roughness and F0.
	float FilmShare(Surface surface, float roughness, float3 f0, float metallic)
	{
		float2 brdf = BRDF::EnvBRDF(roughness, surface.filmFacing);
		float smoothness = saturate(1.0 - roughness);
		// Rough dielectrics yield to the film as on vanilla; metal keeps its lobe.
		float authored = Color::RGBToLuminance(f0 * brdf.x + brdf.y) * lerp(smoothness * smoothness * smoothness, 1.0, metallic);
		return surface.filmReflection / max(surface.filmReflection + authored, 1e-4);
	}

	// ApplyFilm's coverage for the same surface.
	float FilmCoverage(Surface surface, float roughness, float3 f0, float metallic)
	{
		[branch] if (!surface.water) return 0.0;
		return FilmShare(surface, roughness, f0, metallic) * saturate((roughness + surface.filmGloss - 1.0) / max(roughness, 1e-4));
	}

	// The ground's film under a projected decal, without drops or rain flow.
	Surface ResolveProjectedFilm(float3 viewPosition, float3 shadingNormalView, float3 receiverNormalView)
	{
		Surface surface = Native(0.0);
		[branch] if (!Enabled()) return surface;
		surface.water = true;
		float3 worldPosition = FrameBuffer::ViewToWorld(viewPosition);
		float3 shadingNormal = normalize(FrameBuffer::ViewToWorld(shadingNormalView, false));
		float3 vertexNormal = normalize(FrameBuffer::ViewToWorld(receiverNormalView, false));
		float3 puddlePosition = worldPosition + FrameBuffer::CameraPosAdjust.xyz;
		// An override of 0 stops the splashes, so the rain comes in as the addend.
		float rain = SharedData::wetnessEffectsSettings.Wetness * saturate(max(SharedData::wetnessEffectsSettings.MinRainWetness, vertexNormal.z)) * SharedData::wetnessEffectsSettings.MaxRainWetness;
		WetnessEffects::SurfaceWetnessState state = WetnessEffects::GetSurfaceWetnessState(worldPosition, puddlePosition, puddlePosition,
			shadingNormal, vertexNormal, SharedData::GetWaterData(worldPosition).w, Occlusion(worldPosition, shadingNormal), NearFactor(viewPosition.z), 0.0, rain,
			true, false);
		surface.darkening = saturate(state.glossinessAlbedo);
		surface.filmGloss = saturate(1.0 - state.roughness);
		surface.filmFacing = FilmFacing(shadingNormal, vertexNormal, normalize(-worldPosition));
		surface.filmReflection = FilmReflection(state.roughness, surface.filmFacing);
		return surface;
	}
#endif

	// Hair and skin keep a film in MRT2.w in place of the native rain response.
	float RainTransition(float rain, float2 uv, float materialClass)
	{
#ifdef WETNESS_EFFECTS
		[branch] if (!Enabled()) return rain;
		[branch] if (FO4GBufferViews::HoldsFilm(materialClass)) return 0.0;
		return rain * saturate(FO4GBufferViews::Environment.Load(int3(FO4GBufferViews::Texel(uv), 0)).w);
#else
		return rain;
#endif
	}

	// Composite families already hold their MRT2 sample.
	float RainTransition(float rain, float4 environment, float materialClass)
	{
#ifdef WETNESS_EFFECTS
		return Enabled() ? rain * (FO4GBufferViews::HoldsFilm(materialClass) ? 0.0 : saturate(environment.w)) : rain;
#else
		return rain;
#endif
	}

	// FO4: the composite lights its reflections; scene color already holds light.
	float3 ScreenReflection(float3 scene, float sceneWeight, float3 nativeLight, float reflectionMask)
	{
#ifdef WETNESS_EFFECTS
		[branch] if (Enabled() && FO4GBufferViews::IsStandingWater(reflectionMask)) return scene / max(sceneWeight * WaterIntensity * nativeLight, 1e-3);
#endif
		return scene;
	}

	// FO4: record-normal decals blend MRT2 alpha, so they shelter their fade.
	float DecalWetness(float wetness, float3 viewPosition, float3 normalView)
	{
#ifdef WETNESS_EFFECTS
		[branch] if (!Enabled()) return wetness;
		return wetness * Shelter(Occlusion(FrameBuffer::ViewToWorld(viewPosition), normalize(FrameBuffer::ViewToWorld(normalView, false))));
#else
		return wetness;
#endif
	}

	// FO4: decals carry no puddle marker; liquids author near-unit gloss and spec.
	float Liquid(float gloss, float specular)
	{
#ifdef WETNESS_EFFECTS
		return Enabled() ? smoothstep(0.8, 0.9, min(gloss, specular)) : 0.0;
#else
		return 0.0;
#endif
	}

	// FO4: floor decals project onto grass and rubble, where water cannot lie.
	float LiquidCoverage(float liquid, float3 surfaceNormalView, float3 projectionView)
	{
#ifdef WETNESS_EFFECTS
		[branch] if (liquid <= 0.0 || FrameBuffer::ViewToWorld(projectionView, false).z < 0.7) return 1.0;
		return lerp(1.0, smoothstep(0.8, 0.95, dot(surfaceNormalView, projectionView)), liquid);
#else
		return 1.0;
#endif
	}

	// Only level liquid takes the flat water march.
	float LiquidMask(float liquid, float3 surfaceNormalWS, float nativeMask)
	{
#ifdef WETNESS_EFFECTS
		[branch] if (liquid > 0.0) return surfaceNormalWS.z > 0.8 ? FO4GBufferViews::StandingWaterMask : 1.0;
#endif
		return nativeMask;
	}

	struct Decal
	{
		float strength;   // MRT2.z, encoded
		float ownership;  // MRT2 blend: strength, envmap slot and SSR bit
	};

	Decal ResolveDecal(float strength, float liquid, inout float2 surface, float alpha, float NdotV, float2 pixel)
	{
		Decal decal;
		decal.strength = sqrt(strength * 0.02);
		decal.ownership = 1.0;
#ifdef WETNESS_EFFECTS
		[branch] if (!Enabled()) return decal;
		// FO4: strength replaces while gloss and spec blend, so one surface owns it.
		decal.ownership = alpha < 0.5 ? 0.0 : 1.0;
		[branch] if (liquid <= 0.0) return decal;
		float native = strength * CompositeWeight(surface.x, surface.y);
		float film = WaterIntensity * FilmReflection(WetnessEffects::GetSurfaceWetnessRoughness(surface.x), saturate(NdotV));
		// FO4: painted liquids author mirror spec, ten times water's reflectance.
		surface.y = lerp(surface.y, FilmF0 * NativeIntensity, liquid);
		strength = lerp(native, min(native, film), liquid) / CompositeWeight(surface.x, surface.y);
		// The ground keeps its own strength below half alpha, so start near it.
		strength = lerp(min(strength, MinFilmStrength), strength, smoothstep(0.5, 1.0, alpha));
		// FO4: MRT2.z holds eight bits, so a weak strength bands undithered.
		decal.strength = sqrt(strength * 0.02) + (Random::InterleavedGradientNoise(pixel, SharedData::FrameCount) - 0.5) / 255.0;
#endif
		return decal;
	}

	// Projected decals know their receiver only by its view-space normal.
	Decal ResolveProjectedDecal(float strength, inout float2 surface, inout float alpha, out float mask,
		float3 surfaceNormalView, float3 projectionView, float NdotV, float2 pixel)
	{
		float liquid = Liquid(surface.x, surface.y);
		mask = 0.0;
#ifdef WETNESS_EFFECTS
		mask = LiquidMask(liquid, FrameBuffer::ViewToWorld(surfaceNormalView, false), mask);
#endif
		alpha *= LiquidCoverage(liquid, surfaceNormalView, projectionView);
		return ResolveDecal(strength, liquid, surface, alpha, NdotV, pixel);
	}

	float3x3 InverseBasis(float3x3 m)
	{
		float3x3 adjugate = transpose(float3x3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1])));
		return adjugate / dot(m[0], cross(m[1], m[2]));
	}

#ifdef FO4_WETNESS
	struct Inputs
	{
		bool inWorld;  // false for menu item previews
		float wetness;
		float3 worldPosition;
		float3 modelPosition;
		float3 shadingNormal;
		float3 waterNormal;  // the base of the water; shadingNormal without droplets
		float3 vertexNormal;
		float viewDepth;
		float wetnessAdd;  // sweat and water on the actor's clothes and hair
		bool skin;
		bool hair;         // opaque hair, whose film the light passes shade
		bool firstPerson;  // gun, hands and Pip-Boy take beads without a film
		bool puddles;
		bool rainFlow;
		bool attachToModel;
		float2 parallaxOffset;
		float2 surfaceHeight;
	};

	// Upstream Lighting.hlsl EvaluateWallRain, with the occlusion already known.
	WetnessEffects::WallRainState ResolveRainFlow(Inputs input, float3 rainPosition, float3 worldDx, float3 worldDy, float3 rainDx, float3 rainDy, float occlusion, float nearFactor, bool splashes)
	{
		WetnessEffects::WallRainState flow = (WetnessEffects::WallRainState)0;
		[branch] if (input.rainFlow && WetnessEffects::GetWallRainFlowBlend(input.worldPosition, input.vertexNormal, occlusion, nearFactor) > 0.0 &&
					 !(splashes && WetnessEffects::GetSplashCoverage(input.vertexNormal, occlusion) >= 1.0))
		{
			rainPosition += rainDx * input.parallaxOffset.x + rainDy * input.parallaxOffset.y;
			flow = WetnessEffects::GetWallRainState(rainPosition, normalize(input.vertexNormal), worldDx, worldDy, rainDx, rainDy, input.attachToModel);
		}
		return flow;
	}

	Surface Resolve(Inputs input)
	{
		float modelDensity = input.firstPerson ? HeldBeadDensity : 1.0;
		// Differentiate before any branch and before the camera offset costs detail.
		float3 worldDx = ddx(input.worldPosition);
		float3 worldDy = ddy(input.worldPosition);
		float3 rainDx = input.attachToModel ? ddx(input.modelPosition) * modelDensity : worldDx;
		float3 rainDy = input.attachToModel ? ddy(input.modelPosition) * modelDensity : worldDy;
		Surface surface = Native(input.wetness);
		[branch] if (!Enabled() || !input.inWorld) return surface;
		surface.water = true;
		float3 puddlePosition = input.worldPosition + FrameBuffer::CameraPosAdjust.xyz;
		float3 ripplePosition = input.attachToModel ? input.modelPosition * modelDensity : puddlePosition;
		float occlusion = Occlusion(input.worldPosition, input.shadingNormal);
		float nearFactor = NearFactor(input.viewDepth);
		float waterHeight = SharedData::GetWaterData(input.worldPosition).w;
		float rainWetnessOverride = input.firstPerson   ? 0.0 :
		                            input.skin          ? SharedData::wetnessEffectsSettings.SkinWetness * SharedData::wetnessEffectsSettings.Wetness :
		                            input.attachToModel ? ClothWetness * SharedData::wetnessEffectsSettings.Wetness * SharedData::wetnessEffectsSettings.MaxRainWetness :
		                                                  -1.0;
		WetnessEffects::WallRainState rainFlow = ResolveRainFlow(input, ripplePosition, worldDx, worldDy, rainDx, rainDy, occlusion, nearFactor, rainWetnessOverride < 0.0);
		WetnessEffects::SurfaceWetnessState state = WetnessEffects::GetSurfaceWetnessState(input.worldPosition, ripplePosition, puddlePosition,
			input.waterNormal, input.vertexNormal, waterHeight, occlusion, nearFactor, rainWetnessOverride, input.wetnessAdd,
			input.puddles, input.rainFlow, rainFlow, input.surfaceHeight);
		state.roughness = input.hair ? max(state.roughness, HairFilmRoughness) : state.roughness;
		float reach = Shelter(occlusion) * smoothstep(-0.35, 0.0, input.vertexNormal.z);
		// FO4: the film replaces the native wet shine; past its range LOD still has it.
		surface.specular = input.wetness * (1.0 - nearFactor);
		float soaked = saturate(state.glossinessAlbedo);
		// Hair takes upstream's wet albedo in place of the native fade.
		surface.darkening = input.skin && !input.hair ? 0.0 : soaked;
		surface.albedo = lerp(input.wetness, input.hair ? 0.0 : soaked, nearFactor);
		// FO4: one normal serves ground and film, so level ripples act on facing only.
		bool level = input.puddles && input.vertexNormal.z > SharedData::wetnessEffectsSettings.PuddleMaxAngle;
		float relief = level ? 0.0 : (input.attachToModel ? BeadRelief : 1.0);
		surface.filmNormal = normalize(lerp(input.shadingNormal, state.normal, relief));
		surface.waterNormal = state.normal;
		surface.filmGloss = saturate(1.0 - state.roughness);
		surface.filmSpecular = state.glossinessSpecular;
		surface.filmFacing = FilmFacing(state.normal, input.vertexNormal, normalize(-input.worldPosition));
		surface.filmReflection = FilmReflection(state.roughness, surface.filmFacing);
		surface.lightScale = lerp(1.0, reach, nearFactor);
		surface.standingWater = level && state.glossinessSpecular > SharedData::wetnessEffectsSettings.PuddleMinWetness;
		surface.puddleCoverage = surface.standingWater ? smoothstep(SharedData::wetnessEffectsSettings.PuddleMinWetness, 1.0, state.glossinessSpecular) : 0.0;
		return surface;
	}

	float3 FilmNormal(Surface surface, float3x3 worldToBasis)
	{
		return normalize(mul(worldToBasis, surface.filmNormal));
	}

	void ApplyFilmNormal(Surface surface, float3x3 worldToBasis, inout float3 normal)
	{
		[branch] if (!surface.water) return;
		float3 film = FilmNormal(surface, worldToBasis);
		normal = normalize(float3(film.xy, min(film.z, 0.0)));
	}

	// Lighting.hlsl:2857-2867, for skin, whose light passes shade the film.
	void StoreFilm(inout Surface surface, float3 shadingNormal, float response, float droplets)
	{
		surface.lightScale = 0.0;
		[branch] if (!surface.water) return;
		surface.lightScale = 1.0 - WetnessEffects::GetSurfaceWetnessRoughness(max(surface.filmSpecular * response, droplets));
		surface.albedo *= response;
		surface.filmNormal = normalize(lerp(shadingNormal, surface.filmNormal, response));
	}

	void ApplyFilm(inout Surface surface, inout float strength, inout float gloss, inout float specular)
	{
		[branch] if (!surface.water) return;
		float authored = CompositeWeight(gloss, specular);
		// FO4: one lobe serves both, so metal that outshines the film keeps its own.
		float film = WaterIntensity * surface.filmReflection;
		float share = film / max(film + authored * strength, 1e-4);
		float coverage = share * saturate((surface.filmGloss - gloss) / max(1.0 - gloss, 1e-4));
		surface.lightScale *= 1.0 - coverage;
		// Upstream's porosity: envmapped metal does not soak up water.
		surface.darkening *= 1.0 - sqrt(saturate(authored * strength));
		gloss = lerp(gloss, 1.0, coverage);
		float unitWeight = CompositeWeight(gloss, 1.0);
		// FO4: the composite scales with gloss, so the film must not amplify ground.
		specular = max(min(specular, authored / unitWeight), FilmF0 * WaterIntensity * coverage);
		// The composite drops reflections at gloss 0.3, so the lobe fades out there.
		float lobe = film * min(unitWeight, rcp(unitWeight));
		// FO4: decals blend specular but replace strength, so the lobe rides here.
		specular = max(specular, saturate(lobe / max(strength, MinFilmStrength)));
		strength = max(strength, lobe / max(specular, 1e-2));
	}
#endif
}
#endif
