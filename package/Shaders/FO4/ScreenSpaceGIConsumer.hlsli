#ifndef FO4_SSGI_CONSUMER
#define FO4_SSGI_CONSUMER

#include "Common/Color.hlsli"
#include "Common/Shading.hlsli"
#include "Common/Spherical Harmonics/SphericalHarmonics.hlsli"
#include "FO4/AmbientConsumer.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "FO4/HairSpecularConsumer.hlsli"
#include "FO4/ScreenSpaceGI/Contracts.hlsli"

namespace ScreenSpaceGI
{
	Texture2D<float> OcclusionTexture : register(t26);
	Texture2D<float4> BounceLumaTexture : register(t27);
	Texture2D<float2> BounceChromaTexture : register(t28);
	Texture2D<float4> NormalTexture : register(t29);
	Texture2D<float4> SpecularTexture : register(t38);

	// FO4: the unoccluded fraction alone, without the vertex AO division.
	float Visibility(float2 screenPosition)
	{
		[branch] if (!Enabled) return 1.0;
		return 1 - OcclusionTexture.Load(int3(int2(screenPosition), 0));
	}

	float GetSSGIDiffuseY(float4 ilYSh, float3 normalWS)
	{
		return max(0, SphericalHarmonics::FuncProductIntegral(ilYSh, SphericalHarmonics::EvaluateCosineLobe(normalWS)) / Math::PI);
	}

	// CoCg is stored at the scale of the diffuse luma.
	float3 GetSSGIColor(int3 texel, float4 ilYSh, float3 normalWS, float ilY)
	{
		// Band 0 bounds the ratio when the normal differs from the GI pass.
		const float minDiffuseY = max(GetSSGIDiffuseY(ilYSh, 0), EPSILON_DIVISION);
		const float2 coCg = BounceChromaTexture.Load(texel) * (ilY / max(GetSSGIDiffuseY(ilYSh, normalWS), minDiffuseY));
		return max(0, Color::YCoCgToRGB(float3(ilY, coCg)));
	}

	// Upstream a516c4f39 DeferredCompositeCS.hlsl SampleSSGI and main.
	float3 ComposeDiffuse(float2 screenPosition, float3 viewPosition, float3x3 viewToWorld,
		float3 albedo, float3 diffuseColor, float3 specularColor, float vertexAOStore)
	{
		[branch] if (!Enabled) return diffuseColor + specularColor;
		FO4_HAIR_COMPOSE_DIFFUSE(screenPosition, viewPosition, albedo, diffuseColor, specularColor);
		FO4_TRUE_PBR_COMPOSE_HAIR(screenPosition, diffuseColor, specularColor);
		int3 texel = int3(int2(screenPosition), 0);
		float3 normalVS = GBuffer::DecodeNormal(NormalTexture.Load(texel).xy);
		float3 normalWS = normalize(mul(viewToWorld, normalVS));
		float ssgiAo = 1 - OcclusionTexture.Load(texel);
		// FO4: the native emissive attachment alpha supplies upstream Masks2.x.
		float vertexAO = 1.0 - vertexAOStore;
		ssgiAo = saturate(ssgiAo / max(vertexAO, EPSILON_DIVISION));
		float4 ssgiIlYSh = BounceLumaTexture.Load(texel);
		float3 ssgiIl = GetSSGIColor(texel, ssgiIlYSh, normalWS, GetSSGIDiffuseY(ssgiIlYSh, normalWS));
		// FO4: native HDR/albedo are linear; convert once at the upstream colour boundary.
		// FO4: upstream exports the indirect diffuse weight on PBR pixels.
		const float3 baseColor = albedo;
		float skyOpacity = 1.0;
		float3 ambientNormalVS = normalVS;
		FO4_TRUE_PBR_LIT_NORMAL(ambientNormalVS, screenPosition);
		FO4_TRUE_PBR_EXPORTED_ALBEDO(albedo, skyOpacity, screenPosition, ambientNormalVS, viewPosition);
		float3 linAlbedo = albedo;
		float3 multiBounceSSGIAo = MultiBounceAO(linAlbedo, ssgiAo);
		// FO4: native diffuse folds in powered DALC without an upstream Masks.z channel.
		float3 directionalAmbientColor = FO4Ambient::DiffuseAlbedo(viewPosition, normalize(mul(viewToWorld, ambientNormalVS)), albedo, vertexAO, skyOpacity);
		FO4_TRUE_PBR_AMBIENT_OVER_BLACK(diffuseColor, directionalAmbientColor, baseColor);
		diffuseColor = FO4Ambient::SplitOcclusion(diffuseColor, directionalAmbientColor, multiBounceSSGIAo, sqrt(multiBounceSSGIAo));
		diffuseColor += ssgiIl * linAlbedo;
		// Specular stays outside SSGI, as upstream.
		return diffuseColor + specularColor;
	}

	// Upstream a516c4f39 DeferredCompositeCS.hlsl SampleSSGISpecular and main.
	float3 ComposeSpecular(float2 screenPosition, float3x3 viewToWorld,
		float3 viewVS, float3 irradiance, float glossiness, float vertexAOStore)
	{
		[branch] if (!Enabled) return irradiance;
		int3 texel = int3(int2(screenPosition), 0);
		float3 normalVS = GBuffer::DecodeNormal(NormalTexture.Load(texel).xy);
		float3 normalWS = normalize(mul(viewToWorld, normalVS));
		float3 viewWS = normalize(mul(viewToWorld, viewVS));
		float roughness = 1.0 - glossiness;
		sh2 lobe = SphericalHarmonics::FauxSpecularLobe(normalWS, viewWS, roughness);
		float ao = saturate((1.0 - OcclusionTexture.Load(texel)) / max(1.0 - vertexAOStore, EPSILON_DIVISION));
		ao = SpecularOcclusion(saturate(dot(normalWS, viewWS)), roughness * roughness, ao);
		float3 il;
		// FO4: a consumer flag selects HQ specular; upstream uses SSGI_SPECULAR.
		[branch] if (Specular)
		{
			float4 hq = SpecularTexture.Load(texel);
			ao *= 1.0 - hq.a;
			il = hq.rgb;
		}
		else
		{
			float4 ilYSh = BounceLumaTexture.Load(texel);
			il = GetSSGIColor(texel, ilYSh, normalWS, SphericalHarmonics::FuncProductIntegral(ilYSh, lobe));
		}
		irradiance *= ao;
		il = Color::RGBToYCoCg(il);
		if (il.x > 0.0)
			il = max(0, Color::YCoCgToRGB(float3(il.x, lerp(il.yz, Color::RGBToYCoCg(irradiance).yz, 0.5))));
		else
			il = 0;
		return irradiance + il;
	}
}
#endif
