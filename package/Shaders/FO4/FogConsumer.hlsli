#ifndef FO4_FOG_CONSUMER
#define FO4_FOG_CONSUMER

#include "FO4/ImageBasedLightingConsumer.hlsli"

// Fog sites compile away unless IBL tints them.
#ifdef IBL
#	define FO4_FOG_VANILLA_COLOR(color, viewPosition) FO4IBL::Fog(color, viewPosition)
#	define FO4_FOG_FORWARD_COLOR(color, screenPosition) FO4IBL::ForwardFog(color, screenPosition)
#else
#	define FO4_FOG_VANILLA_COLOR(color, viewPosition) (color)
#	define FO4_FOG_FORWARD_COLOR(color, screenPosition) (color)
#endif
#endif
