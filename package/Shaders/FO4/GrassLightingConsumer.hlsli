#ifndef FO4_GRASS_LIGHTING_CONSUMER_HLSLI
#define FO4_GRASS_LIGHTING_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#ifdef GRASS_LIGHTING
#	include "Common/FrameBuffer.hlsli"
#	include "FO4/FO4ShaderData.hlsli"
#	include "FO4/GBufferViews.hlsli"
#	ifdef FO4_TRUE_PBR
#		include "FO4/TruePBR/Record.h"
#	endif

// FO4: one free G-buffer byte carries upstream's ClumpNormal to the lights.
namespace FO4GrassLighting
{
	// Hemisphere octahedral, 4 bits an axis; dither hides the steps, 0 is no grass.
	float EncodeClump(float3 clumpNormalWS, float noise)
	{
		clumpNormalWS.z = max(clumpNormalWS.z, 0.0);
		const float2 p = clumpNormalWS.xy / dot(abs(clumpNormalWS), 1.0);
		const float2 cell = min(floor((float2(p.x + p.y, p.x - p.y) * 0.5 + 0.5) * 15.0 + noise), 15.0);
		return max(cell.x * 16.0 + cell.y, 1.0) / 255.0;
	}

	float3 DecodeClump(float encoded)
	{
		const float code = round(encoded * 255.0);
		const float2 e = float2(floor(code / 16.0), fmod(code, 16.0)) * (2.0 / 15.0) - 1.0;
		const float2 p = float2(e.x + e.y, e.x - e.y) * 0.5;
		return normalize(float3(p, 1.0 - abs(p.x) - abs(p.y)));
	}

	// The pixel's clump normal in view space, zero off grass.
	float3 LoadClump(float2 pixelPosition, float materialClass)
	{
		float3 clumpNormal = 0.0;
		[branch] if (SharedData::grassLightingSettings.ClumpShading > 0.0)
		{
			const int3 texel = int3(int2(pixelPosition), 0);
			const float4 aux = FO4GBufferViews::Aux.Load(texel);
			// A ground mark in G says that A holds an object's lean.
			float encoded = aux.y > 0.0 ? 0.0 : aux.w;
#	ifdef FO4_TRUE_PBR
			// PBR lobes use that byte; grass leaves this one free.
			[branch] if (TruePBRRecord::IsClassTag(materialClass))
				encoded = TruePBRRecord::IsGrassClassTag(materialClass) ? FO4GBufferViews::Environment.Load(texel).y : 0.0;
#	endif
			[branch] if (encoded > 0.0)
				clumpNormal = normalize(FrameBuffer::WorldToView(DecodeClump(encoded), false));
		}
		return clumpNormal;
	}

	// Upstream's GrassLighting::GetClumpLightVisibility; its header cannot join.
	float LightVisibility(float3 clumpNormal, float3 lightDirection)
	{
		return any(clumpNormal != 0.0) ? lerp(1.0, saturate(dot(clumpNormal, lightDirection) * 0.5 + 0.5), SharedData::grassLightingSettings.ClumpShading) : 1.0;
	}

	float Visibility(float2 pixelPosition, float materialClass, float3 lightDirection)
	{
		return LightVisibility(LoadClump(pixelPosition, materialClass), lightDirection);
	}

	// The raster light's visibility; FO4LocalLightColor applies it.
	static float RasterLight = 1.0;
}

// For light passes that read no material of their own.
#	define FO4_GRASS_CLUMP_CLASS(pixelPosition) FO4GBufferViews::Material.Load(int3(int2(pixelPosition), 0)).w
#	define FO4_GRASS_CLUMP_DECODE(clump, pixelPosition, materialClass) \
		const float3 clump = FO4GrassLighting::LoadClump(pixelPosition, materialClass)
#	define FO4_GRASS_CLUMP_SCALE(clump, lightDirection, lightColor) \
		lightColor *= FO4GrassLighting::LightVisibility(clump, lightDirection)
#	define FO4_GRASS_CLUMP_RASTER(pixelPosition, materialClass, lightDirection) \
		FO4GrassLighting::RasterLight = FO4GrassLighting::Visibility(pixelPosition, materialClass, lightDirection)
#	define FO4_GRASS_CLUMP_RASTER_COLOR(lightColor) ((lightColor) * FO4GrassLighting::RasterLight)
#	define FO4_GRASS_CLUMP_SUN(shadow, softShadow, pixelPosition, materialClass, lightDirection) \
		FO4_SHADOW_LIGHT_MUL(shadow, softShadow, FO4GrassLighting::Visibility(pixelPosition, materialClass, lightDirection))
#else
#	define FO4_GRASS_CLUMP_DECODE(clump, pixelPosition, materialClass)
#	define FO4_GRASS_CLUMP_SCALE(clump, lightDirection, lightColor)
#	define FO4_GRASS_CLUMP_RASTER(pixelPosition, materialClass, lightDirection)
#	define FO4_GRASS_CLUMP_RASTER_COLOR(lightColor) (lightColor)
#	define FO4_GRASS_CLUMP_SUN(shadow, softShadow, pixelPosition, materialClass, lightDirection)
#endif
#endif
