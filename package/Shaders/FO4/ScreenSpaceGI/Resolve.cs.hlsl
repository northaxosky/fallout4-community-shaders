#ifdef THREE_QUARTER_RES
#	include "FO4/ScreenSpaceGI/Grid.hlsli"
#else
#	include "ScreenSpaceGI/common.hlsli"
#endif

Texture2D<float> Depth : register(t0);
Texture2D<float> Occlusion : register(t1);
Texture2D<float4> Luma : register(t2);
Texture2D<float2> Chroma : register(t3);

RWTexture2D<float> OutputAO : register(u0);
RWTexture2D<float4> OutputY : register(u1);
RWTexture2D<float2> OutputCoCg : register(u2);

// The preset path has diffuse GI only. Keep the shared upsampler's edge
// criterion and inverse-depth correction with the true fractional footprint.
[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	if (any(pixel >= uint2(FrameDim)))
		return;

#ifdef THREE_QUARTER_RES
	float2 p = (pixel + 0.5) * RcpFrameDim * OUT_FRAME_DIM - 0.5;
#else
	float2 p = (pixel + 0.5) / (1u << RES_MIP) - 0.5;
#endif
	int2 base = int2(floor(p));
	float2 t = frac(p);
	float4 weights = float4(1.0 - t.x, t.x, 1.0 - t.x, t.x) * float4(1.0 - t.y, 1.0 - t.y, t.y, t.y);
	uint2 taps[4];
	float4 depth;
	[unroll] for (uint i = 0; i < 4; ++i)
	{
		// The active rectangle can be smaller than the allocated history.
		taps[i] = uint2(clamp(base + int2(i & 1, i >> 1), 0, int2(OUT_FRAME_DIM) - 1));
		depth[i] = READ_DEPTH(Depth, taps[i]);
	}

	float farZ = max(max(depth.x, depth.y), max(depth.z, depth.w));
	float nearZ = min(min(depth.x, depth.y), min(depth.z, depth.w));
	if (farZ - nearZ >= 0.1 * dot(depth, 0.25.xxxx)) {
#ifdef THREE_QUARTER_RES
		weights /= abs(depth - Depth[pixel]) + 1e-5;
#else
		// Keep the integer-grid kernel's original depth-only edge weights.
		weights = rcp(abs(depth - Depth[pixel]) + 1e-5);
#endif
		weights /= max(dot(weights, 1.0.xxxx), 1e-12);
	}

	float ao = 0;
	float4 y = 0;
	float2 coCg = 0;
	[unroll] for (uint tap = 0; tap < 4; ++tap)
	{
		ao += Occlusion[taps[tap]] * weights[tap];
		y += Luma[taps[tap]] * weights[tap];
		coCg += Chroma[taps[tap]] * weights[tap];
	}
	OutputAO[pixel] = ResolveAO(ao);
	OutputY[pixel] = y;
	OutputCoCg[pixel] = coCg;
}
