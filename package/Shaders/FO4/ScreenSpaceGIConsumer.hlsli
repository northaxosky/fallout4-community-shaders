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

	float FilteredOcclusion(int3 texel)
	{
		float sum = OcclusionTexture.Load(texel);
		[branch] if (FilterTaps == 0) return sum;

		static const int2 offsets[8] = {
			int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1),
			int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1)
		};
		// FO4 keeps the original allocation when the dynamic viewport shrinks.
		const int2 last = max(int2(RenderSize), 1) - 1;
		float3 normal = GBuffer::DecodeNormal(NormalTexture.Load(texel).xy);
		float total = 1.0;
		[loop] for (uint i = 0; i < FilterTaps; ++i)
		{
			int2 xy = clamp(texel.xy + offsets[i] * int(FilterRadius), int2(0, 0), last);
			int3 neighbour = int3(xy, 0);
			float3 other = GBuffer::DecodeNormal(NormalTexture.Load(neighbour).xy);
			float weight = saturate(8.0 * dot(normal, other) - 7.0) * (i < 4 ? 0.5 : 0.25);
			sum += OcclusionTexture.Load(neighbour) * weight;
			total += weight;
		}
		return sum / total;
	}

	// FO4: the unoccluded fraction alone, without the vertex AO division.
	float Visibility(float2 screenPosition)
	{
		[branch] if (!GIActive || !FO4SharedData::EnabledScreenSpaceGI) return 1.0;
		return saturate(1 - Amount * FilteredOcclusion(int3(int2(screenPosition), 0)));
	}

	// Scale only the residual occlusion. Scaling before removing the baked
	// vertex term also changes the point at which visibility saturates.
	float SurfaceVisibility(int3 texel, float vertexAO)
	{
		float visibility = saturate((1 - FilteredOcclusion(texel)) / max(vertexAO, EPSILON_DIVISION));
		return saturate(lerp(1.0, visibility, Amount));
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
		[branch] if (!GIActive || !FO4SharedData::EnabledScreenSpaceGI) return diffuseColor + specularColor;
		FO4_HAIR_COMPOSE_DIFFUSE(screenPosition, viewPosition, albedo, diffuseColor, specularColor);
		int3 texel = int3(int2(screenPosition), 0);
		float3 normalVS = GBuffer::DecodeNormal(NormalTexture.Load(texel).xy);
		float3 normalWS = normalize(mul(viewToWorld, normalVS));
		// FO4: the native emissive attachment alpha supplies upstream Masks2.x.
		float vertexAO = 1.0 - vertexAOStore;
		float ssgiAo = SurfaceVisibility(texel, vertexAO);
		float4 ssgiIlYSh = BounceLumaTexture.Load(texel);
		// FO4: upstream exports the indirect diffuse weight on PBR pixels.
		float skyOpacity = 1.0;
		float3 ambientNormalVS = normalVS;
		FO4_TRUE_PBR_EXPORT_INDIRECT(ambientNormalVS, albedo, skyOpacity, screenPosition, viewPosition);
		// FO4: the native albedo is linear already.
		float3 linAlbedo = albedo;
		float3 ssgiIl;
		if (Preset) {
			float2 ssgiIlCoCg = BounceChromaTexture.Load(texel);
			// PresetGI integrates the cosine before filtering all three channels.
			ssgiIl = max(0, Color::YCoCgToRGB(float3(ssgiIlYSh.x, ssgiIlCoCg))) * Indirect;
			if (Combined)
				return diffuseColor * MultiBounceAO(linAlbedo, ssgiAo) + specularColor * ssgiAo + ssgiIl * linAlbedo;
		} else {
			ssgiIl = GetSSGIColor(texel, ssgiIlYSh, normalWS, GetSSGIDiffuseY(ssgiIlYSh, normalWS));
		}
		float3 multiBounceSSGIAo = MultiBounceAO(linAlbedo, ssgiAo);
		// FO4: native diffuse folds in powered DALC without an upstream Masks.z channel.
		float3 directionalAmbientColor = FO4Ambient::DiffuseAlbedo(viewPosition, normalize(mul(viewToWorld, ambientNormalVS)), albedo, vertexAO, skyOpacity);
		diffuseColor = FO4Ambient::SplitOcclusion(diffuseColor, directionalAmbientColor, multiBounceSSGIAo, sqrt(multiBounceSSGIAo));
		diffuseColor += ssgiIl * linAlbedo;
		// Specular stays outside SSGI, as upstream.
		return diffuseColor + specularColor;
	}

	// Upstream a516c4f39 DeferredCompositeCS.hlsl SampleSSGISpecular and main.
	float3 ComposeSpecular(float2 screenPosition, float3x3 viewToWorld,
		float3 viewVS, float3 irradiance, float glossiness, float vertexAOStore)
	{
		[branch] if (!GIActive || !FO4SharedData::EnabledScreenSpaceGI) return irradiance;
		int3 texel = int3(int2(screenPosition), 0);
		float3 normalVS = GBuffer::DecodeNormal(NormalTexture.Load(texel).xy);
		float3 normalWS = normalize(mul(viewToWorld, normalVS));
		float3 viewWS = normalize(mul(viewToWorld, viewVS));
		float roughness = 1.0 - glossiness;
		sh2 lobe = SphericalHarmonics::FauxSpecularLobe(normalWS, viewWS, roughness);
		float ao = SurfaceVisibility(texel, 1.0 - vertexAOStore);
		ao = SpecularOcclusion(saturate(dot(normalWS, viewWS)), roughness * roughness, ao);
		// SSIL supplies diffuse bounce only.
		if (Preset)
			return irradiance * ao;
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
