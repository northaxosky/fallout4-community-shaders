#ifndef FO4_REAL_RAIN_CONSUMER_HLSLI
#define FO4_REAL_RAIN_CONSUMER_HLSLI

#if defined(ENVCUBE_RAIN) && defined(REAL_RAIN)
#	define FO4_REAL_RAIN

#	include "FO4/FO4ShaderData.hlsli"
#	define RAIN_SKY_CUBE_REGISTER t87
#	include "RealRain/NearDrop.hlsli"

#	if defined(PSHADER)
#		include "FO4/EffectShadowSampling.hlsli"
#		include "FO4/ForwardPosition.hlsli"
#		include "FO4/WorldShadowConsumer.hlsli"
#		if defined(VOLUMETRIC_SHADOWS)
#			include "FO4/VolumetricShadowsConsumer.hlsli"
#		endif
#		if defined(DYNAMIC_CUBEMAPS)
#			include "FO4/DynamicCubemaps/DynamicCubemaps.hlsli"
#		endif

Texture2D<float4> TexRaindropNormals : register(t86);

namespace FO4RealRain
{
	// Upstream's GetDirLightColor.
	float3 GetDirLightColor(float3 worldPosition)
	{
		float3 color = SharedData::DirLightColor.xyz;
#		if defined(VOLUMETRIC_SHADOWS)
		// FO4: the cascade map toggles live, so its consumer gates the lookup.
		color *= FO4VolumetricShadows::GetSoftShadow(FrameBuffer::WorldToView(worldPosition));
#		endif
#		if defined(FO4_WORLD_SHADOW)
		if (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld)
			color *= WorldShadow::GetMultFromWorldPosition(worldPosition);
#		endif
		return color;
	}

	float3 GetReflection(float3 direction, float contrast)
	{
#		if defined(DYNAMIC_CUBEMAPS)
		// FO4: the cubes stay null until their first capture.
		[branch] if (DynamicCubemaps::IsUsable()) return ColorManagement::SceneToLinear(DynamicCubemaps::EnvReflectionsTexture.SampleLevel(LinearSampler, direction, 0).xyz);
#		endif
		return Raindrop::BackgroundLight(direction, LinearSampler, contrast);
	}

	float4 GetDropColor(float3 screenPosition, float4 raindropData)
	{
		float4 raindropNormal = TexRaindropNormals.Sample(LinearSampler, raindropData.xy);
		// FO4: the last whole density unit fades in through its own draw.
		raindropNormal.w *= raindropData.w;
		const float3 worldPosition = FO4Forward::WorldPosition(screenPosition);

		// FO4: the view-facing frame needs no winding flip.
		const Raindrop::NearDrop drop = Raindrop::GetNearDrop(raindropNormal, raindropData.xyz, worldPosition, false);

		const float contrast = SharedData::realRainSettings.RainContrast;
		const float3 reflectColor = GetReflection(drop.reflectDir, contrast);
		const float3 refractColor = Raindrop::BackgroundLight(drop.refractDir, LinearSampler, contrast);
		float3 directLighting = Raindrop::ShadeDrop(drop, ColorManagement::SceneToLinear(GetDirLightColor(worldPosition)), SharedData::DirLightDirection.xyz, LightDisk::DirectionalSource(), 0.0);
		directLighting += Raindrop::ListedLighting(drop, worldPosition);

		return float4(ColorManagement::LinearToScene(refractColor * drop.transmittance + reflectColor * drop.fresnel + directLighting), drop.alpha);
	}
}
#	endif
#	if defined(VSHADER)
#		include "FO4/Permutation.hlsli"

namespace FO4RealRain
{
	/** @return xy: raindrop texture UV, z: coverage, w: the draw's fade. */
	float4 PlaceDrop(float3 seed, float2 corner, float3 engineOffset, float3 volumeCenter, float drawFade, float boxSize,
		float4x4 worldViewProj, float3 engineMotion, out float3 position, out float4 clipPosition)
	{
		// FO4: whole volumes are extra draws, so the draw stands in for the copy.
		const Raindrop::Variant variant = Raindrop::GetVariant(seed + Permutation::WeatherDrawIndex * boxSize);
		const float3 cell = (Raindrop::GetVolumeOffset(variant, engineOffset, volumeCenter) + seed) / boxSize;
		position = frac(cell) * boxSize + (volumeCenter - boxSize * 0.5);

		corner = sign(corner);
		float4 raindropData;
		clipPosition = Raindrop::PlaceDrop(variant, float4(position, 1.0), corner, worldViewProj, engineMotion, raindropData.z);
		raindropData.xy = lerp(SharedData::realRainSettings.TextureBounds.xy, SharedData::realRainSettings.TextureBounds.zw, step(0, corner));
		raindropData.w = drawFade;
		return raindropData;
	}
}
#	endif
#endif
#endif
