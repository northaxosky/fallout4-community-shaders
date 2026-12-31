#ifndef FO4_SHADER_FIXES_HLSLI
#define FO4_SHADER_FIXES_HLSLI
// SHADER_FIXES implies the substrate, which declares GuardedPow.
#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"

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

	// A strand direction longer than 1 lifts the base above 1, and pow blows up.
	float HairLobeBase(float x)
	{
#ifdef SHADER_FIXES
		return saturate(x);
#else
		return max(x, 0.0);
#endif
	}

#ifdef FO4CS_SUBSTRATE
	// One frame-wide switch keeps the MRT3 writer and every reader in step.
	bool HairDirectionEncoded()
	{
		return (FO4SharedData::ShaderFixesFlags & ShaderFixesFlags::EncodedHairDirection) != 0;
	}
#endif

	// MRT3 is UNORM, so vanilla's signed hair strand direction clamps at zero.
	float3 EncodeHairDirection(float3 direction)
	{
#ifdef FO4CS_SUBSTRATE
		return HairDirectionEncoded() ? direction * 0.5 + 0.5 : direction;
#else
		return direction;
#endif
	}

	float3 HairDirection(float4 material)
	{
#ifdef FO4CS_SUBSTRATE
		return HairDirectionEncoded() ? material.xyz * 2.0 - 1.0 : material.xyz;
#else
		return material.xyz;
#endif
	}

	// MRT3 as vanilla stored it, for readers taking hair xyz as material data.
	float4 VanillaMaterial(float4 material)
	{
#ifdef FO4CS_SUBSTRATE
		if (FO4GBufferViews::IsHair(material.w) && HairDirectionEncoded())
			material.xyz = saturate(material.xyz * 2.0 - 1.0);
#endif
		return material;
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
