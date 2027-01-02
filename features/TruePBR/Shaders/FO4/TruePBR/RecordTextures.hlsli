#ifndef FO4_TRUE_PBR_RECORD_TEXTURES_HLSLI
#define FO4_TRUE_PBR_RECORD_TEXTURES_HLSLI

// The host binds these only for a record that has them.
#if defined(BSLIGHTING_PS_SOURCE)
// FO4: the forward family owns t4 and t6; its maps share the diffuse sampler.
Texture2D<float4> g_tPbrDisplacement : register(t82);
Texture2D<float4> g_tPbrFeatures0 : register(t83);
Texture2D<float4> g_tPbrFeatures1 : register(t84);
#	define g_sPbrDisplacement diffuseSampler
#	define g_sPbrFeatures0 diffuseSampler
#	define g_sPbrFeatures1 diffuseSampler
#else
Texture2D<float4> g_tPbrDisplacement : register(t4);
SamplerState g_sPbrDisplacement : register(s4);
#	if GRADIENT_REMAP
// FO4: the engine's palette holds t5.
Texture2D<float4> g_tPbrFeatures0 : register(t8);
SamplerState g_sPbrFeatures0 : register(s8);
#	else
Texture2D<float4> g_tPbrFeatures0 : register(t5);
SamplerState g_sPbrFeatures0 : register(s5);
#	endif
Texture2D<float4> g_tPbrFeatures1 : register(t6);
SamplerState g_sPbrFeatures1 : register(s6);
#endif
#endif
