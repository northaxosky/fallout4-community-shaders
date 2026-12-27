#ifndef FO4_FOG
#define FO4_FOG

#include "FO4/FogConsumer.hlsli"

// FO4: height/distance fog shared by the BSDFComposite fog variants.

namespace FO4Fog
{
	// cb12 fog block (BSGraphics::State::fogState) plus cb2 sun glare.
	struct Params
	{
		float4 distanceAndLowHeightRamps;
		float4 color0;  // Near low fog color; w is the power.
		float4 color1;  // Near high fog color; w is the clamp.
		float4 color2;  // Far low fog color; w scales high density.
		float4 color3;  // Far high fog color.
		float4 heightRamps;
		float4 sunDirection;  // Towards the sun, in a_toPoint's space; w is the glare intensity.
		float4 sunColor;      // w is the glare power.
	};

	struct Result
	{
		float3 color;  // Sun-lit fog color
		float amount;  // Blend weight over the scene
	};

	Params MakeParams(float4 a_distanceAndLowHeightRamps, float4 a_color0, float4 a_color1, float4 a_color2,
		float4 a_color3, float4 a_heightRamps, float4 a_sunDirection, float4 a_sunColor)
	{
		Params fog;
		fog.distanceAndLowHeightRamps = a_distanceAndLowHeightRamps;
		fog.color0 = a_color0;
		fog.color1 = a_color1;
		fog.color2 = a_color2;
		fog.color3 = a_color3;
		fog.heightRamps = a_heightRamps;
		fog.sunDirection = a_sunDirection;
		fog.sunColor = a_sunColor;
		return fog;
	}

	// a_toPoint: camera to shaded point, any space. a_height: world Z.
	Result Evaluate(Params a_fog, float3 a_toPoint, float a_height)
	{
		float distanceSquared = dot(a_toPoint, a_toPoint);
		float distanceRamp = sqrt(distanceSquared) * a_fog.distanceAndLowHeightRamps.x - a_fog.distanceAndLowHeightRamps.z;
		float distanceFactor = saturate(distanceRamp);
		float2 heightWeights = saturate(a_height.xx * a_fog.heightRamps.xy - a_fog.heightRamps.zw);
		float heightWeight = lerp(heightWeights.x, heightWeights.y, distanceFactor);

		float clampValue = a_fog.color1.w;
		if (distanceRamp > 0.75)
			clampValue = min(clampValue + (distanceFactor - 0.75) * 4.0 * (1.0 - clampValue), 1.0);
		float nearEscape = distanceRamp < 0.015 ? distanceFactor * 66.666672 : 1.0;
		float intensity = min(pow(distanceFactor, a_fog.color0.w), clampValue);
		float density = 1.0 - heightWeight + heightWeight * a_fog.color2.w;

		float3 lowColor = lerp(a_fog.color0.xyz, a_fog.color2.xyz, intensity);
		float3 highColor = lerp(a_fog.color1.xyz, a_fog.color3.xyz, intensity);
		Result result;
		result.color = FO4_FOG_VANILLA_COLOR(lerp(lowColor, highColor, heightWeight), a_toPoint);
		result.amount = intensity * density * nearEscape;

		float3 viewDirection = a_toPoint * rsqrt(distanceSquared);
		float sunFactor = pow(max(dot(viewDirection, a_fog.sunDirection.xyz), 0.0), a_fog.sunColor.w) * a_fog.sunDirection.w;
		result.color = lerp(result.color, a_fog.sunColor.xyz, sunFactor);
		return result;
	}

	// Thin fog desaturates towards the luminance; stock leaves the weight open.
	float3 Desaturate(Params a_fog, Result a_result, float3 a_color, bool a_limitWeight)
	{
		float3 fogColor = a_result.color;
		if (a_result.amount < a_fog.color1.w) {
			float gray = dot(a_color, float3(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0));
			fogColor = lerp(fogColor, gray.xxx, a_limitWeight ? saturate(gray) : gray);
		}
		return fogColor;
	}

	float3 Apply(Params a_fog, float3 a_color, float3 a_toPoint, float a_height, bool a_limitWeight)
	{
		Result fog = Evaluate(a_fog, a_toPoint, a_height);
		return lerp(a_color, Desaturate(a_fog, fog, a_color, a_limitWeight), fog.amount);
	}
}

// The composite's cb12 fog block with a per-variant sun glare source.
#define FO4_FOG_PARAMS(sunDirection, sunColor)                                                                   \
	FO4Fog::MakeParams(FogDistanceAndLowHeightRamps, FogColor0, FogColor1, FogColor2, FogColor3, FogHeightRamps, \
		sunDirection, sunColor)
#endif
