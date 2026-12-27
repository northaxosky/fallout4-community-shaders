#ifndef FO4_GBUFFER_VIEWS_HLSLI
#define FO4_GBUFFER_VIEWS_HLSLI

// FO4: host-bound, since these stages do not own the G-buffer views.
namespace FO4GBufferViews
{
	Texture2D<float4> Albedo : register(t69);
	Texture2D<float4> Normal : register(t70);
	Texture2D<float4> Material : register(t71);
	Texture2D<float4> Emissive : register(t72);
	// Prepass MRT2: .x reflection mask, .y envmap slot id, .w wetness light scale.
	Texture2D<float4> Environment : register(t43);

	// FO4: native masks are zero or one, so the half value marks level water.
	static const float StandingWaterMask = 0.5;

	bool IsStandingWater(float reflectionMask)
	{
		return reflectionMask > 0.1 && reflectionMask < 0.9;
	}

	// One step off the native value marks water that outshines the surface.
	float MarkWetReflection(float reflectionMask)
	{
		return abs(saturate(reflectionMask) - 1.0 / 255.0);
	}

	bool IsWaterReflection(float reflectionMask)
	{
		return min(reflectionMask, 1.0 - reflectionMask) > 0.5 / 255.0;
	}

	// Light passes address the G-buffer by uv; dynamic resolution scales it.
	int2 Texel(float2 uv)
	{
		uint width, height;
		Environment.GetDimensions(width, height);
		return int2(uv * float2(width, height));
	}

	// One texel: filtering native mask edges would read as water.
	bool IsStandingWater(float2 uv)
	{
		return IsStandingWater(Environment.Load(int3(Texel(uv), 0)).x);
	}
}
#endif
