#ifndef FO4_SHADER_FIXES_HLSLI
#define FO4_SHADER_FIXES_HLSLI
// SHADER_FIXES implies the substrate, which declares GuardedPow.
#include "FO4/FO4ShaderData.hlsli"

namespace ShaderFixes
{
	// Vanilla pow-by-log2 inputs can dip below zero, which makes log2 NaN.
	float3 LogInput(float3 x)
	{
#ifdef SHADER_FIXES
		return max(x, 0.0);
#else
		return x;
#endif
	}

	// A fully clamped LogInput is zero, and normalize(0) is NaN.
	float3 NormalizeOrZero(float3 x)
	{
#ifdef SHADER_FIXES
		float lengthSquared = dot(x, x);
		return lengthSquared > 0.0 ? x * rsqrt(lengthSquared) : 0.0;
#else
		return normalize(x);
#endif
	}

	float Pow(float x, float power)
	{
#ifdef SHADER_FIXES
		return GuardedPow(x, power);
#else
		return pow(x, power);
#endif
	}

	// max(N.V, N.L) is 0 only when N.L <= 0; 0 * Inf there is NaN.
	float LitOnly(float nDotL, float value)
	{
#ifdef SHADER_FIXES
		return nDotL > 0.0 ? value : 0.0;
#else
		return value;
#endif
	}
}
#endif
