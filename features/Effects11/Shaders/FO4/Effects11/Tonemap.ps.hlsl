#define PSHADER
#ifndef FO4CS_SUBSTRATE
#	define FO4CS_SUBSTRATE
#endif
#define HDR_OUTPUT
#define BLEND 4
#define FO4_EFFECTS11

Texture2D<float4> EffectOutput : register(t83);
#include "ISHDR.hlsl"
