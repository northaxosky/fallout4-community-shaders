#define PSHADER
#ifndef FO4CS_SUBSTRATE
#	define FO4CS_SUBSTRATE
#endif
#define HDR_OUTPUT
#ifdef FO4_UNFILTERED_GAMMA
// ISGammaLUT normally applies the image space's 3D LUT after the cinematic pass.
// Compile the same gamma and display paths without the LUT for presets that opt out.
#	include "ISGamma.hlsl"
#else
#	define BLEND 4
#	define FO4_EFFECTS11
#	include "FO4/FO4SharedData.hlsli"

Texture2D<float4> EffectOutput : register(t89);
#	include "ISHDR.hlsl"
#endif
