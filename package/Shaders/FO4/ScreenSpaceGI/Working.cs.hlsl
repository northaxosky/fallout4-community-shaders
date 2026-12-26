#include "FO4/ScreenSpaceGI/Grid.hlsli"

#if defined(SSGI_HISTORY)
// Keep the shared history rejection. Its 2x2 sky mask assumes the gather
// is centred on a texel corner, which is only true at integer reductions.
#	ifdef GI
#		define SSGI_SURFACE
#		undef GI
#	endif
#	define main Reproject
#	include "ScreenSpaceGI/radianceDisocc.cs.hlsl"
#	undef main
#	ifdef SSGI_SURFACE
#		define GI

float3 SurfaceRadiance(uint2 pixel)
{
	const uint2 size = uint2(FrameDim);
	const uint2 grid = uint2(OUT_FRAME_DIM);
	const uint2 position = (pixel * 2u + 1u) * size - grid;
	const uint2 base = position / (2u * grid);
	const float2 weight = float2(position - base * 2u * grid) / float2(2u * grid);
	// Centre the gather on the four selected taps. A unit axis extends
	// the first texel via the clamp sampler, never into inactive storage.
	const float2 uv = min(base + 1u, size - 1u) * RcpTexDim;
	const float4 surfaces = srcNDCDepth.GatherRed(samplerPointClamp, uv) < 1.0;
	const float4 weights = surfaces *
		float4(1.0 - weight.x, weight.x, weight.x, 1.0 - weight.x) *
		float4(weight.y, weight.y, 1.0 - weight.y, 1.0 - weight.y);
	const float sum = dot(weights, 1.0.xxxx);
	[branch] if (sum == 0.0)
		return 0.0;
	return float3(
		dot(srcDiffuse.GatherRed(samplerPointClamp, uv), weights),
		dot(srcDiffuse.GatherGreen(samplerPointClamp, uv), weights),
		dot(srcDiffuse.GatherBlue(samplerPointClamp, uv), weights)) / sum;
}
#	endif

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	if (any(pixel >= uint2(OUT_FRAME_DIM)))
		return;
	Reproject(pixel);
#	ifdef SSGI_SURFACE
	if (READ_DEPTH(srcCurrDepth, pixel) >= FP_Z) {
		const float3 scene = PreExposure::Decode(SurfaceRadiance(pixel)) * GIStrength;
		outRadianceDisocc[pixel] = filterInf(filterNaN(ColorManagement::SceneToLinear(scene)));
	}
#	endif
}
#elif defined(SSGI_BLUR)
#	include "ScreenSpaceGI/blur.cs.hlsl"
#else
#	error Missing three-quarter GI pass
#endif
