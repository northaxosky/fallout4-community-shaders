#ifndef FO4_TRUE_PBR_COMPOSITE_HLSLI
#define FO4_TRUE_PBR_COMPOSITE_HLSLI

#include "FO4/AmbientConsumer.hlsli"
#include "FO4/ForwardPosition.hlsli"
#include "FO4/GBuffer.hlsli"
#include "FO4/TruePBR/Lighting.hlsli"
#ifdef SSGI
#	include "FO4/ScreenSpaceGIConsumer.hlsli"
#endif
#ifdef DYNAMIC_CUBEMAPS
#	include "FO4/DynamicCubemaps/Composite.hlsli"
#endif

namespace FO4TruePBR
{
	// FO4: scene radiance a puddle's march hit; W is its confidence.
	static float4 ScreenReflection = 0.0;

	// Whole-color SSAO would also darken direct light and emission.
	float3 Resolve(float2 a_pixelPosition, float3 a_color, float a_ssao, SamplerState a_sampler)
	{
		const int3 texel = int3(int2(a_pixelPosition), 0);
		const Surface surface = Decode(a_pixelPosition, FO4GBufferViews::Material.Load(texel));
		const float3 normalView = FO4GBuffer::DecodeViewNormal(FO4GBufferViews::Normal.Load(texel).xy);
		const float3 viewPosition = FO4Forward::SceneViewPosition(a_pixelPosition);
		const float3 viewDirection = normalize(-viewPosition);
		const float vertexAOStore = FO4GBufferViews::Emissive.Load(texel).w;
		const float3 viewerNormal = ViewerNormal(surface, normalView, viewDirection);
		const float NdotV = saturate(dot(viewerNormal, viewDirection));
		const float vertexAO = 1.0 - vertexAOStore;
		const IndirectLobeWeights lobes = IndirectLobes(surface, normalView, viewDirection);
		const float roughness = surface.material.Roughness;
		const float alpha = roughness * roughness;

#ifdef SSGI
		// SSGI's own visibility already occludes diffuse and environment.
		const bool composed = ScreenSpaceGI::Enabled;
		const float transmittedAO = composed ? saturate(ScreenSpaceGI::Visibility(a_pixelPosition) / max(vertexAO, EPSILON_DIVISION)) : a_ssao;
#else
		const bool composed = false;
		const float transmittedAO = a_ssao;
#endif
		const float ssao = composed ? 1.0 : a_ssao;

		const float3 diffuseAlbedo = lobes.diffuse;
		const float3 normalWorld = normalize(FrameBuffer::ViewToWorld(normalView, false));
		const float3 ambient = FO4Ambient::DiffuseAlbedo(viewPosition, normalWorld, diffuseAlbedo, vertexAO, surface.foliageOpacity);
		const float3 litColor = composed ? a_color : a_color + AmbientOverBlack(ambient, surface.material.BaseColor);
		float3 color = FO4Ambient::SplitOcclusion(litColor, ambient, MultiBounceAO(diffuseAlbedo, ssao), 1.0);
		// Lighting.hlsl:3613-3638.
		[branch] if (surface.thinNormals)
			color += MultiBounceAO(diffuseAlbedo, transmittedAO) *
		             (FO4Ambient::Transmitted(viewPosition, normalWorld, normalWorld, lobes.frontTransmission, vertexAO, surface.foliageOpacity) +
						 FO4Ambient::Transmitted(viewPosition, normalWorld, -normalWorld, lobes.backTransmission, vertexAO, surface.foliageOpacity));

#ifdef DYNAMIC_CUBEMAPS
		DynamicCubemaps::Surface environmentSurface;
		environmentSurface.positionView = viewPosition;
		environmentSurface.normalView = viewerNormal;
		const DynamicCubemaps::Environment environment = DynamicCubemaps::SampleEnvironment(environmentSurface, roughness, a_sampler);
		float3 radiance = environment.environment + environment.sky;
#	ifdef SSGI
		radiance = ScreenSpaceGI::ComposeSpecular(a_pixelPosition, (float3x3)FrameBuffer::CameraViewInverse, viewDirection, radiance, 1.0 - roughness, vertexAOStore);
#	else
		radiance *= SpecularOcclusion(NdotV, alpha, ssao);
#	endif
		color += lobes.specular * lerp(radiance, ScreenReflection.xyz, ScreenReflection.w);
#endif
		return color;
	}
}
#endif
