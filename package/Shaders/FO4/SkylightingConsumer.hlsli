#ifndef FO4_SKYLIGHTING_CONSUMER
#define FO4_SKYLIGHTING_CONSUMER

#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "FO4/SunShadowFamilies.hlsli"
#include "FO4/TruePBRConsumer.hlsli"

#ifdef SKYLIGHTING
// FO4: directional families with sun lobes read visibility at t53.
#	if defined(FO4_SUN_SHADOWED_FAMILY) || (defined(DIRECTIONAL) && defined(BSDFLIGHT_PS_UNSHADOWED))
#		define SKYLIGHTING_SHADOW_VIS
#	endif
// FO4: pixel and compute lighting read the probe array at the same slot.
#	define SKYLIGHTING_PROBE_REGISTER t50
// FO4: compute lighting reads coverage too; upstream names only PS slots.
#	define SKYLIGHTING_COVERAGE_REGISTER t51
#	define SKYLIGHTING_ZENITH_REGISTER t52
#	include "Common/Color.hlsli"
#	include "Skylighting/Skylighting.hlsli"
#endif

namespace Skylighting
{
#ifdef IBL
	// FO4: both scalars of one probe sample for a composite reflection.
	struct SpecularVisibility
	{
		float specular;
		float visibility;
	};

	SpecularVisibility Unoccluded()
	{
		SpecularVisibility result;
		result.specular = 1.0;
		result.visibility = 1.0;
		return result;
	}
#	define FO4_SPECULAR_UNOCCLUDED Skylighting::Unoccluded()
#else
	// FO4: only IBL reads the cosine visibility, so other builds keep the scalar.
	typedef float SpecularVisibility;
#	define FO4_SPECULAR_UNOCCLUDED 1.0
#endif

#ifdef SKYLIGHTING
	// FO4: shadow visibility of the last SampleShadowVisibility; lobes share it.
	static float ShadowVisibility = 1.0;

	// FO4: one receiver per invocation; later calls reuse its sample.
	static bool ProbesSampled = false;
	static sh2 ProbesSH = 0;

	sh2 SampleProbes(float3 positionMS, float3 normalWS)
	{
		[branch] if (!ProbesSampled)
		{
#	ifdef SKYLIGHTING_SHADOW_VIS
			// FO4: SampleShadowVisibility runs first and fills this cache when unclamped.
			float unusedVisibility;
			ProbesSH = Sample(positionMS, normalWS, unusedVisibility, false);
#	else
			ProbesSH = Sample(positionMS, normalWS);
#	endif
			ProbesSampled = true;
		}
		return ProbesSH;
	}

	// Upstream's composite takes the faded cosine lobe, without vertex AO.
	float GetCompositeDiffuse(sh2 skylightingSH, float3 positionMS, float3 normalWS)
	{
		return EvaluateDiffuse(skylightingSH, normalWS, GetFadeOutFactor(positionMS));
	}

	// FO4: ambient is a linear addend and gamma is the identity, so scale it.
	float3 GetAmbientScale(sh2 skylightingSH, float3 positionMS, float3 normalWS, float3 albedo, float vertexAO)
	{
		return MultiBounceAO(albedo, GetSkylightingDiffuse(skylightingSH, positionMS, normalWS, vertexAO));
	}

	float3 GetAmbientScale(float3 viewPosition, float3 normalView, float3 albedo, float vertexAO)
	{
		[branch] if (FO4SharedData::EnabledSkylighting == 0) return 1.0;
		float3 positionMS = FrameBuffer::ViewToWorld(viewPosition);
		float3 normalWS = normalize(FrameBuffer::ViewToWorld(normalView, false));
		return GetAmbientScale(SampleProbes(positionMS, normalWS), positionMS, normalWS, albedo, vertexAO);
	}

	float3 GetAmbientScale(float2 pixelPosition, float3 viewPosition, float3 normalView)
	{
		[branch] if (FO4SharedData::EnabledSkylighting == 0) return 1.0;
		int3 texel = int3(int2(pixelPosition), 0);
		float3 albedo = FO4GBufferViews::Albedo.Load(texel).xyz;
		// FO4: upstream passes the exported indirect albedo.
		FO4_TRUE_PBR_EXPORTED_ALBEDO(albedo, pixelPosition, normalView, viewPosition);
		// FO4: MRT4 alpha stores 1 - vertexAO, upstream's Masks2.x.
		return GetAmbientScale(viewPosition, normalView, albedo, 1.0 - FO4GBufferViews::Emissive.Load(texel).w);
	}

	// FO4: composite reflections share upstream's lobe; positions are view space.
	SpecularVisibility GetSpecularVisibilityRoughness(float3 viewPosition, float3 normalView, float roughness)
	{
		// FO4: the interior branch samples EnvTexture and never reads visibility.
		[branch] if (SharedData::InInterior || FO4SharedData::EnabledSkylighting == 0) return FO4_SPECULAR_UNOCCLUDED;
		float3 positionMS = FrameBuffer::ViewToWorld(viewPosition);
		float3 normalWS = normalize(FrameBuffer::ViewToWorld(normalView, false));
		float3 V = normalize(FrameBuffer::ViewToWorld(-viewPosition, false));
		// Normal-biased: a reflection-vector bias shows the probe grid.
		sh2 skylightingSH = SampleSpecular(SampleProbes(positionMS, normalWS), positionMS);
		float fadeOut = GetHorizontalFadeOutFactor(positionMS);
#	ifdef IBL
		SpecularVisibility result;
		result.specular = EvaluateSpecular(skylightingSH, SphericalHarmonics::FauxSpecularLobe(normalWS, V, roughness), fadeOut);
		result.visibility = EvaluateVisibility(skylightingSH, fadeOut);
		return result;
#	else
		return EvaluateSpecular(skylightingSH, SphericalHarmonics::FauxSpecularLobe(normalWS, V, roughness), fadeOut);
#	endif
	}

	// FO4: lighting evaluates the ambient gradient at several directions per pixel.
	static float3 AmbientScale = 1.0;

#	ifdef SKYLIGHTING_SHADOW_VIS
	static bool SoftSunOptIn = false;

	// FO4: back-light power (MRT0.a) or rolloff (MRT3.z) stands in for the flags.
	void SetSoftSunOptIn(float4 albedoSample, float4 matSample)
	{
		SoftSunOptIn = albedoSample.w > 0.0 || matSample.z > 0.0;
	}

	bool SoftSunVisibilityApplies()
	{
		return FO4SharedData::EnabledSkylighting != 0 && SoftSunOptIn;
	}

	void SampleShadowVisibility(float3 viewPosition, float3 normalView)
	{
		[branch] if (!SoftSunVisibilityApplies()) return;
		float3 positionMS = FrameBuffer::ViewToWorld(viewPosition);
		float3 normalWS = normalize(FrameBuffer::ViewToWorld(normalView, false));
		// Height clamped so visibility stays valid above the volume, unlike the diffuse fade.
		const float3 positionVisibility = ClampToArrayHeight(positionMS);
		const sh2 sh = Sample(positionVisibility, normalWS, ShadowVisibility);
		// One probe pass serves both lookups when the height clamp leaves the position unchanged.
		[branch] if (positionVisibility.z == positionMS.z)
		{
			ProbesSH = sh;
			ProbesSampled = true;
		}
	}

#	endif
#endif

#ifdef SKYLIGHTING_FULLSCREEN_DEBUG
	// FO4: composite families share no normal input; a producer isolates it.
	bool TryGetDebugColor(float2 pixelPosition, out float4 color)
	{
		color = 0.0;
		if (FO4SharedData::DebugOwner != FullscreenDebugOwner::Skylighting || FO4SharedData::DebugMode == 0)
			return false;
		uint2 dimensions;
		FO4SharedData::DebugTexture.GetDimensions(dimensions.x, dimensions.y);
		if (any(dimensions == 0))
			return false;
		color = FO4SharedData::DebugTexture.Load(int3(min(uint2(pixelPosition), dimensions - 1), 0));
		return true;
	}
#endif
}

// Lighting call sites stay declarative and compile away without the feature.
#ifdef SKYLIGHTING
#	define FO4_AMBIENT_SKYLIGHTING_SET(pixelPosition, viewPosition, normalView) \
		Skylighting::AmbientScale = Skylighting::GetAmbientScale(pixelPosition, viewPosition, normalView)
#	define FO4_AMBIENT_SKYLIGHTING(ambient) ((ambient) * Skylighting::AmbientScale)
#	define FO4_SKYLIGHTING_SPECULAR_ROUGHNESS(viewPosition, normalView, roughness) Skylighting::GetSpecularVisibilityRoughness(viewPosition, normalView, roughness)
#else
#	define FO4_AMBIENT_SKYLIGHTING_SET(pixelPosition, viewPosition, normalView)
#	define FO4_AMBIENT_SKYLIGHTING(ambient) (ambient)
#	define FO4_SKYLIGHTING_SPECULAR_ROUGHNESS(viewPosition, normalView, roughness) FO4_SPECULAR_UNOCCLUDED
#endif

// Sun lobes use probe visibility where upstream's SHADOW_VIS does.
#ifdef SKYLIGHTING_SHADOW_VIS
#	define FO4_SKYLIGHTING_SOFT_SHADOW(softShadow, viewPosition, normalView) \
		Skylighting::SampleShadowVisibility(viewPosition, normalView);        \
		float softShadow = Skylighting::ShadowVisibility
#endif
#endif
