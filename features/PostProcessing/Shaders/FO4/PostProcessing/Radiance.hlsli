#ifndef FO4_POST_RADIANCE
#define FO4_POST_RADIANCE

// Inspect the exponent bits. FXC can fold isfinite under the renderer's
// optimisation flags. Keep valid channels, including signed scene values.
float3 FiniteRadiance(float3 value)
{
	return (asuint(value) & 0x7f800000u) != 0x7f800000u ? value : 0.0;
}

#endif
