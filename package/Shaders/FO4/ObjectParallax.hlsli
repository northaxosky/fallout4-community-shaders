#ifndef FO4_OBJECT_PARALLAX_HLSLI
#define FO4_OBJECT_PARALLAX_HLSLI

// The includer adds ExtendedMaterials first.
namespace FO4Parallax
{
	// Lighting.hlsl:1507-1510: quality steps down over the last quarter.
	float ShadowQuality(float a_viewZ)
	{
		const float farFade = smoothstep(0.75 * ExtendedMaterials::ParallaxCheapDistance, ExtendedMaterials::ParallaxCheapDistance, a_viewZ);
		return lerp(ExtendedMaterials::ParallaxNearShadowQuality, ExtendedMaterials::ParallaxFarShadowQuality, farFade);
	}

	// The warping fix keeps HeightScale and flattens only grazing, bent faces.
	DisplacementParams ObjectParams(float3 a_position, float3 a_vertexNormal, float3 a_viewDirection, bool a_marches)
	{
		DisplacementParams params;
		params.DisplacementScale = 1.f;
		params.DisplacementOffset = 0.f;
		params.HeightScale = 1;
		params.FlattenAmount = 0;
#if !MODELSPACENORMALS
		// FO4: only the marcher reads this; upstream runs it on all EMAT draws.
		if (SharedData::extendedMaterialSettings.EnableParallaxWarpingFix && SharedData::extendedMaterialSettings.EnableParallax && a_marches) {
			float3 ndx = ddx(a_vertexNormal);
			float3 ndy = ddy(a_vertexNormal);
			float3 fdx = ddx(a_position);
			float3 fdy = ddy(a_position);
			float fragSize = rcp(length(max(abs(fdx), abs(fdy))));
			float curvature = length(max(abs(ndx), abs(ndy))) * fragSize;
			float3 flatWorldNormal = normalize(-cross(fdx, fdy));
			float normalSmoothness = saturate(1.0 - dot(a_vertexNormal, flatWorldNormal));
			float facing = saturate(dot(a_vertexNormal, a_viewDirection));
			float grazing = 1.0 - facing;
			float bend = saturate(normalSmoothness + curvature);
			float silhouette = saturate(grazing - facing);
			// Cap FlattenAmount: 1/facing explodes at grazing angles.
			params.FlattenAmount = saturate(silhouette * bend * rcp(max(facing, 0.0625)));
		}
#endif
		return params;
	}
}
#endif
