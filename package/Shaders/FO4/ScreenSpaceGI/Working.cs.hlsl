#ifdef THREE_QUARTER_RES
#	include "FO4/ScreenSpaceGI/Grid.hlsli"
#endif

#if defined(SSGI_HISTORY)
// Use the shared bindings, surface rejection and history taps. The pinned
// shared pass predates Skyrim's camera compensation in radianceDisocc.
#	define main SharedHistory
#	include "ScreenSpaceGI/radianceDisocc.cs.hlsl"
#	undef main

#	if defined(GI) && defined(THREE_QUARTER_RES)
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
	[branch] if (sum == 0.0) return 0.0;
	return float3(
			   dot(srcDiffuse.GatherRed(samplerPointClamp, uv), weights),
			   dot(srcDiffuse.GatherGreen(samplerPointClamp, uv), weights),
			   dot(srcDiffuse.GatherBlue(samplerPointClamp, uv), weights)) /
	       sum;
}
#	endif

#	ifdef TEMPORAL_DENOISER
void Reproject(uint2 pixel, float2 uv, float depth)
{
	const float2 prev = uv + FULLRES_LOAD(srcMotionVec, pixel, uv * (FrameDim * RcpTexDim), samplerLinearClamp).xy;
	float2 stationary = uv;
	float weight = 0.0, frames = 0.0;
	half ao = 0.0;
	half4 y = 0.0, specular = 0.0;
	half2 coCg = 0.0;
	half3 ambient = 0.0;
	if (depth >= FP_Z && depth <= DepthFadeRange.y && all(prev >= 0.0) && all(prev <= 1.0)) {
		const float3 view = ScreenToViewPosition(uv, depth);
		const float3 world = ViewToWorldPosition(view, FrameBuffer::CameraViewInverse) + FrameBuffer::CameraPosAdjust.xyz;
		const float3 relative = world - FrameBuffer::CameraPreviousPosAdjust.xyz;
		const float4 clip = mul(FrameBuffer::CameraPreviousViewProjUnjittered, float4(relative, 1.0));
		if (clip.w > 0.0) {
			const float2 projected = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
			if (all(projected >= 0.0) && all(projected < 1.0))
				stationary = projected;
		}
		const float2 position = prev * OUT_FRAME_DIM - 0.5;
		const int2 base = int2(floor(position));
		const float2 f = frac(position);
		[unroll] for (uint i = 0; i < 4; ++i)
		{
			const int2 offset = int2(i & 1u, i >> 1u);
			const int2 tap = base + offset;
			if (any(tap < 0) || any(tap >= int2(OUT_FRAME_DIM)))
				continue;
			const float2 w = lerp(1.0 - f, f, float2(offset));
			readHistory(depth, world, tap, w.x * w.y,
				ao, y, coCg, ambient, frames, specular, weight);
		}
		if (weight > 1e-2) {
			const float scale = rcp(weight + EPSILON_WEIGHT_SUM);
			frames *= scale;
			ao *= scale;
			y *= scale;
			coCg *= scale;
		}
	}

	// Limit lag to 16 pixels at 2160p, excluding the camera's own motion.
	const float2 motion = (prev - stationary) * float2(FrameDim.x * RcpFrameDim.y, 1.0);
	const float cap = min(max((16.0 / 2160.0) / max(length(motion), 1e-6), 2.0), MaxAccumFrames);
	const float previous = frames * 255.0 * (weight < 1e-2 ? 0.5 : 1.0);
	outAccumFrames[pixel] = max(1.0, min(previous + 1.0, cap)) / 255.0;
	outRemappedAo[pixel] = ao;
	outRemappedIlY[pixel] = y;
	outRemappedIlCoCg[pixel] = coCg;
}
#	endif

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	if (any(pixel >= uint2(OUT_FRAME_DIM)))
		return;
	const float depth = READ_DEPTH(srcCurrDepth, pixel);
	const float2 uv = (pixel + 0.5) * RCP_OUT_FRAME_DIM;
#	ifdef TEMPORAL_DENOISER
	Reproject(pixel, uv, depth);
#	else
	if (depth < FP_Z) {
		outAccumFrames[pixel] = 1.0 / 255.0;
		outRemappedAo[pixel] = 0.0;
		outRemappedIlY[pixel] = 0.0;
		outRemappedIlCoCg[pixel] = 0.0;
	}
#	endif
#	ifdef GI
	float3 radiance = 0.0;
	if (depth >= FP_Z) {
#		ifdef THREE_QUARTER_RES
		const float3 source = SurfaceRadiance(pixel);
#		else
		const float3 source = LoadSurfaceRadiance(pixel, uv * (FrameDim * RcpTexDim));
#		endif
		const float3 scene = PreExposure::Decode(source) * GIStrength;
		radiance = filterInf(filterNaN(ColorManagement::SceneToLinear(scene)));
	}
	outRadianceDisocc[pixel] = radiance;
#	endif
}
#elif defined(SSGI_BLUR)
#	define main SharedBlur
#	include "ScreenSpaceGI/blur.cs.hlsl"
#	undef main

// Keep the shared Poisson kernel. Snap once on the active grid before
// reading any surface, including the last partial row at odd resolutions.
[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	const uint2 size = uint2(OUT_FRAME_DIM);
	if (any(pixel >= size))
		return;
	const float2 frameScale = FrameDim * RcpTexDim;
	const float2 uv = (pixel + 0.5) * RCP_OUT_FRAME_DIM;
	const float depth = READ_DEPTH(srcDepth, pixel);
	const float3 origin = ScreenToViewPosition(uv, depth);
	const float3 normal = GBuffer::DecodeNormal(FULLRES_LOAD(srcNormalRoughness, pixel, uv * frameScale, samplerLinearClamp).xy);

	float radius = BlurRadius;
	float angle = Math::HALF_PI;
#	ifdef TEMPORAL_DENOISER
	float frames = srcAccumFrames[pixel];
	radius = lerp(radius, 2.0, rcp(1.0 + frames * 255.0));
	angle *= 1.0 - 0.8 * sqrt(saturate(frames * 255.0 / MaxAccumFrames));
#	endif
	const float2x3 basis = getKernelBasis(normal, normal) * (radius * depth * NDCToViewMul.x * RCP_OUT_FRAME_DIM.x);
	float4 y = srcIlY[pixel];
	float2 coCg = srcIlCoCg[pixel];
	float sum = 1.0;
	for (uint i = 0; i < 8; ++i) {
		const float3 sampleView = origin + basis[0] * g_Poisson8[i].x + basis[1] * g_Poisson8[i].y;
		const float2 projected = FrameBuffer::ViewToUV(sampleView);
		if (any(projected < 0.0) || any(projected > 1.0))
			continue;
		const uint2 tap = min(uint2(projected * OUT_FRAME_DIM), size - 1u);
		const float2 centre = (tap + 0.5) * RCP_OUT_FRAME_DIM;
		const float3 position = ScreenToViewPosition(projected, READ_DEPTH(srcDepth, tap));
		const float3 other = GBuffer::DecodeNormal(FULLRES_LOAD(srcNormalRoughness, tap, centre * frameScale, samplerPointClamp).xy);
		float weight = GaussianWeight(g_Poisson8[i].z);
		weight *= saturate(1.0 - abs(dot(normal, position - origin)) * DistanceNormalisation);
		weight *= 1.0 - saturate(FastMath::acosFast4(saturate(dot(other, normal))) / angle);
		weight = max(weight, 0.01);
		y += srcIlY[tap] * weight;
		coCg += srcIlCoCg[tap] * weight;
#	ifdef TEMPORAL_DENOISER
		frames += srcAccumFrames[tap] * weight;
#	endif
		sum += weight;
	}
	outIlY[pixel] = y / sum;
	outIlCoCg[pixel] = coCg / sum;
#	ifdef TEMPORAL_DENOISER
	outAccumFrames[pixel] = frames / sum;
#	endif
}
#else
#	error Missing preset GI pass
#endif
