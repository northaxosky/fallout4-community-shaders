#ifndef FO4_LIGHT_LIMIT_FIX_RASTER_HLSLI
#define FO4_LIGHT_LIMIT_FIX_RASTER_HLSLI

#include "FO4/GrassLightingConsumer.hlsli"
#include "FO4/PresetLighting.hlsli"

#ifdef LIGHT_LIMIT_FIX
#	include "FO4/LightLimitFixConsumer.hlsli"
// FO4: raster local lights read per-draw b11, not LLF lists.
cbuffer LightLimitFixDraw : register(b11)
{
	LightLimitFix::Light LightLimitFixLight;
};
#endif

float3 FO4LocalLightColor(float3 nativeColor)
{
#if defined(DIRECTIONAL) || defined(AMBIENT)
	return FO4_GRASS_CLUMP_RASTER_COLOR(nativeColor);
#else
#	ifdef LIGHT_LIMIT_FIX
	nativeColor = FO4LightLimitFix::GetColor(nativeColor, LightLimitFixLight);
#	endif
	return FO4_GRASS_CLUMP_RASTER_COLOR(FO4Preset::LocalLight(nativeColor));
#endif
}
float FO4LocalLightAttenuation(float distance, float nativeAttenuation)
{
#ifdef LIGHT_LIMIT_FIX
	return FO4LightLimitFix::GetAttenuation(LightLimitFixLight, distance, nativeAttenuation);
#else
	return nativeAttenuation;
#endif
}
bool FO4LocalLightNegligible(float attenuation)
{
#ifdef LIGHT_LIMIT_FIX
	if (FO4SharedData::EnabledLightLimitFix != 0 &&
		(LightLimitFixLight.lightFlags & LightLimitFix::LightFlags::InverseSquare) != 0)
		return attenuation < 1e-5;
#endif
	return attenuation <= 0.001;
}
#endif
