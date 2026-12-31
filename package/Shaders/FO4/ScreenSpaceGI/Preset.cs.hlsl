// Use the shared GI bindings, noise and horizon functions. The preset pass
// weights each newly blocked sector by its distance from the receiver.
#ifdef THREE_QUARTER_RES
#	include "FO4/ScreenSpaceGI/Grid.hlsli"
#endif
#define main SharedGI
#include "ScreenSpaceGI/gi.cs.hlsl"
#undef main
#include "FO4/ScreenSpaceGI/Contracts.hlsli"

namespace PresetGI
{
	uint Sectors(float front, float back, float side, float tilt)
	{
		float2 angles = side < 0 ? float2(front, back) : -float2(back, front);
		// Basic AO bins equal angles. The smooth distribution favours sectors facing the receiver.
		float2 arc = saturate((angles + tilt) * Math::INV_PI + 0.5);
		return HorizonBitmask(ScreenSpaceGI::ComplexAO ? smoothstep(0.0, 1.0, arc) : arc);
	}

	// Both pyramids have the same allocation, but normals start on the
	// working grid. Clamp to the populated cells and the physical mip.
	uint2 LastCell(float2 active, uint level)
	{
		return min((max(uint2(active), 1u) - 1u) >> level, max(uint2(TexDim) >> level, 1u) - 1u);
	}

	// A point lookup scales UV by the physical mip size. If a mip dropped
	// a row or column, select the cell written by the 2x2 reduction instead.
	float2 PointUV(float2 uv, float2 active, float2 scale, float mip, uint lastLevel)
	{
		// Half and quarter resolution discard partial working pixels even
		// when every physical mip divides evenly.
		float2 coords = uv * scale;
		[branch] if (any(uint2(TexDim) & ((1u << lastLevel) - 1u)) || any(active != floor(active)))
		{
			uint level = min(uint(mip + 0.5), lastLevel);
			uint2 cell = min(uint2(uv * active) >> level, LastCell(active, level));
			coords = (float2(cell) + 0.5) / max(uint2(TexDim) >> level, 1u);
		}
		return coords;
	}

	// Project the ray onto the depth grid. The pyramid covers 2^level display
	// pixels per texel, including a partial last tile on a cropped viewport.
	float OcclusionDepth(float2 uv, float mip, uint lastLevel, float pointDepth)
	{
		uint level = min(uint(mip + 0.5), lastLevel);
		[branch] if (mip != float(ScreenSpaceGI::SourceMip)) return pointDepth;
		uint2 last = LastCell(FrameDim, level);
		float2 projected = uv * FrameDim * exp2(-float(level));
		float2 pos = clamp(projected - 0.5, 0.0, float2(last));
		uint2 a = uint2(pos);
		uint2 b = uint2(ceil(pos));
		float2 f = frac(pos);
		float2 top = float2(srcWorkingDepth.Load(int3(a, level)), srcWorkingDepth.Load(int3(b.x, a.y, level)));
		float2 bottom = float2(srcWorkingDepth.Load(int3(a.x, b.y, level)), srcWorkingDepth.Load(int3(b, level)));
		// Check the footprint before blending. A small weight can hide a large
		// depth step and move a silhouette across the receiver's horizon.
		float2 lo = min(top, bottom);
		float2 hi = max(top, bottom);
		if (max(hi.x, hi.y) - min(lo.x, lo.y) >= Thickness) {
			float2 nearest = f.y < 0.5 ? top : bottom;
			return f.x < 0.5 ? nearest.x : nearest.y;
		}
		float2 row = lerp(top, bottom, f.y);
		return lerp(row.x, row.y, f.x);
	}

	void Integrate(uint2 pixel, float2 uv, float z, float3 normal, out float ao, out float4 luma, out float2 chroma)
	{
		const float3 origin = ScreenToViewPosition(uv, z);
		const float3 eye = normalize(-origin);
#ifdef TEMPORAL_DENOISER
		const float2 noise = SpatioTemporalNoise(pixel, SharedData::FrameCountAlwaysActive);
#else
		const float2 noise = SpatioTemporalNoise(pixel, SharedData::FrameCount);
#endif
		uint width, height, levels;
		srcWorkingDepth.GetDimensions(0, width, height, levels);
		const float2 frameScale = FrameDim * RcpTexDim;
		// Depth starts at display resolution. Normals and radiance start on the working grid.
#ifdef THREE_QUARTER_RES
		const float depthBias = log2(FrameDim.x * RCP_OUT_FRAME_DIM.x);
#else
		const float depthBias = RES_MIP;
#endif
		const float radius = max(MinScreenRadius, EffectRadius / (z * NDCToViewMul.x * RCP_OUT_FRAME_DIM.x));
		const float occlusionRadius = AORadius * EffectRadius;
		const float invRadius = rcp(max(occlusionRadius, EPSILON_DIVISION));
		// Continue the diffuse search across the visible hemisphere. A fixed
		// world radius collapses to a handful of pixels on distant receivers.
		uint steps = NumSteps;
#ifdef GI
		float local = radius * GIRadius;
		float extent = length(OUT_FRAME_DIM);
		if (local >= 1.0 && local < extent)
			steps += (uint)ceil(log2(extent / local));
#endif
		float coverage = 0.0;
		float3 incoming = 0.0;

		for (uint slice = 0; slice < NumSlices; ++slice) {
			float3 direction = 0.0;
			sincos(Math::PI * (slice + noise.x) / NumSlices, direction.y, direction.x);
			float3 tangent = normalize(direction - dot(direction, eye) * eye);
			float across = dot(tangent, normal);
			float facing = dot(normal, eye);
			float tilt = sign(across) * ACosClamped(saturate(facing * rsqrt(max(across * across + facing * facing, EPSILON_LENGTH_SQ))));
			float jitter = frac(noise.y + slice * 0.61803398875);
			uint blocked = 0;
			uint lit = 0;
			[unroll] for (int side = -1; side <= 1; side += 2)
			{
				[loop] for (uint step = 0; step < steps; ++step)
				{
					float u = (step + jitter) / NumSteps;
					float offset = u * u * radius + 1.3;
#ifdef GI
					// One stratified sample per octave. Reuse the near horizon mask
					// so a distant surface cannot shine through a closer one.
					if (step >= NumSteps)
						offset = local * exp2(float(step - NumSteps) + jitter);
#endif
					float2 sampleUV = uv + side * offset * float2(direction.x, -direction.y) * RCP_OUT_FRAME_DIM;
					if (step < NumSteps && offset >= radius)
						continue;
					if (any(sampleUV < 0.0) || any(sampleUV >= 1.0)) {
						if (step >= NumSteps)
							break;
						continue;
					}
					// The offset counts working pixels. Depth starts at display resolution.
					float mip = clamp(log2(offset) + depthBias - 3.3, float(ScreenSpaceGI::SourceMip), 4.0);
					float depth = srcWorkingDepth.SampleLevel(samplerPointClamp, PointUV(sampleUV, FrameDim, frameScale, mip, levels - 1u), mip);
					if (step < NumSteps) {
						float aoDepth = OcclusionDepth(sampleUV, mip, levels - 1u, depth);
						float3 delta = ScreenToViewPosition(sampleUV, aoDepth) - origin;
						float d2 = max(dot(delta, delta), EPSILON_LENGTH_SQ);
						float invDistance = rsqrt(d2);
						bool occluder = d2 < occlusionRadius * occlusionRadius;
						if (occluder && ScreenSpaceGI::RejectSelf && dot(delta - eye * Thickness, normal) <= 0.0) {
							// A wall can cross the receiver plane without belonging to the receiver.
							// Only reject a crossing slab if its normal faces the same hemisphere.
							uint level = min(uint(max(mip - depthBias, 0.0) + 0.5), levels - 1u);
							uint2 cell = min(uint2(sampleUV * OUT_FRAME_DIM) >> level, LastCell(OUT_FRAME_DIM, level));
							float3 surface = GBuffer::DecodeNormal(srcNormal.Load(int3(cell, level)));
							occluder = dot(surface, normal) <= 0.0;
						}
						if (occluder) {
							float front = ACosClamped(dot(delta, eye) * invDistance);
							float back = ACosClamped(HorizonCosBack(delta, eye, Thickness));
							uint mask = Sectors(front, back, side, tilt);
							// Near-to-far traversal assigns coincident sectors to the first hit.
							coverage += countbits(mask & ~blocked) * saturate(1.0 - d2 * invDistance * invRadius);
							blocked |= mask;
						}
					}
#ifdef GI
					// Keep the shared diffuse transport radius independent of AO.
					if (step < NumSteps && offset >= local)
						continue;
					float3 delta = ScreenToViewPosition(sampleUV, depth) - origin;
					float d2 = max(dot(delta, delta), EPSILON_LENGTH_SQ);
					float invDistance = rsqrt(d2);
					// Light samples represent solid angle. Integrate sin(theta) over
					// the visible part of the slice before applying the receiver cosine.
					// Limit the shared 300-unit GI slab to the preset's bounce radius.
					// Thickness controls ambient occlusion only.
					float2 bounds = float2(dot(delta, eye) * invDistance, HorizonCosBack(delta, eye, min(EffectRadius * GIRadius, 300.0)));
					float2 arc = 1.0 - clamp(bounds, -1.0, 1.0);
					float2 sector = side < 0 ? arc : -arc.yx;
					uint giMask = HorizonBitmask(saturate(0.5 * (sector + 1.0 + sin(tilt))));
					uint hits = countbits(giMask & ~lit);
					lit |= giMask;
					if (hits) {
						// Only the depth pyramid starts at display resolution.
						float level = max(mip - depthBias, 0.0);
						float2 coords = PointUV(sampleUV, OUT_FRAME_DIM, OUT_FRAME_SCALE, level, levels - 1u);
						float3 source = GBuffer::DecodeNormal(srcNormal.SampleLevel(samplerPointClamp, coords, level));
						if (dot(origin + delta, source) > 0.0)
							source = -source;
						float3 ray = delta * invDistance;
						// The depth slab covers the visible arc, independent of the emitter normal.
						// Evaluate receiver incidence at the slab midpoint in solid angle.
						float axis = 0.5 * (bounds.x + bounds.y);
						float3 radial = ray - eye * dot(ray, eye);
						float3 mid = axis * eye + radial * sqrt(saturate(1.0 - axis * axis) / max(dot(radial, radial), EPSILON_LENGTH_SQ));
						float cosine = saturate(dot(normal, mid));
						float sourceCosine = -dot(source, ray);
						if (cosine > 0.0 && sourceCosine > 0.0) {
							float boost = 1.0 + GIDistanceCompensation * smoothstep(0.0, max(GICompensationMaxDist, EPSILON_DIVISION), offset / radius * EffectRadius);
							float3 light = srcRadiance.SampleLevel(samplerPointClamp, coords, level) * max(0.0, boost * hits * cosine * sourceCosine);
							incoming += light;
						}
					}
#endif
				}
			}
		}
		float scale = (1.0 - GetDepthFade(z)) / (32.0 * NumSlices);
		ao = saturate(coverage * scale);
		float3 color = Color::RGBToYCoCg(incoming);
		// The hemisphere spans 2 pi steradians. Divide irradiance by pi
		// here so all three channels use the same Lambertian normalisation.
		luma = float4(color.x * (2.0 * scale), 0.0, 0.0, 0.0);
		chroma = color.yz * (2.0 * scale * GISaturation);
	}

#ifdef TEMPORAL_DENOISER
	void Accumulate(uint2 pixel, inout float ao, inout float4 luma, inout float2 chroma)
	{
		float frames = srcAccumFrames[pixel] * 255.0;
		if (frames <= 1.0)
			return;
		float historyAO = srcPrevAo[pixel];
		float4 historyY = srcPrevY[pixel];
		float2 historyC = srcPrevCoCg[pixel];
		// Bound young history to the reprojected cross and the current sample.
		if (rcp(frames) >= 0.15) {
			float lo = ao, hi = ao;
			float4 loY = luma, hiY = luma;
			float2 loC = chroma, hiC = chroma;
			const int2 offsets[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
			[unroll] for (uint i = 0; i < 4; ++i)
			{
				int2 p = clamp(int2(pixel) + offsets[i], 0, int2(OUT_FRAME_DIM) - 1);
				float a = srcPrevAo[p];
				float4 y = srcPrevY[p];
				float2 c = srcPrevCoCg[p];
				lo = min(lo, a);
				hi = max(hi, a);
				loY = min(loY, y);
				hiY = max(hiY, y);
				loC = min(loC, c);
				hiC = max(hiC, c);
			}
			historyAO = clamp(historyAO, lo, hi);
			historyY = clamp(historyY, loY, hiY);
			historyC = clamp(historyC, loC, hiC);
		}
		ao = lerp(historyAO, ao, rcp(frames));
		luma = lerp(historyY, luma, rcp(frames));
		chroma = lerp(historyC, chroma, rcp(frames));
	}
#endif
}

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	if (any(pixel >= uint2(OUT_FRAME_DIM)))
		return;
	float2 frameScale = FrameDim * RcpTexDim;
	float2 uv = (pixel + 0.5) * RCP_OUT_FRAME_DIM;
	float z = READ_DEPTH(srcWorkingDepth, pixel);
	float3 normal = GBuffer::DecodeNormal(FULLRES_LOAD(srcNormal, pixel, uv * OUT_FRAME_SCALE, samplerLinearClamp));
	outPrevGeo[pixel] = float3(z, GBuffer::EncodeNormal(ViewToWorldVector(normal, FrameBuffer::CameraViewInverse)));
	float ao = 0.0;
	float4 luma = 0.0;
	float2 chroma = 0.0;
	if (z > FP_Z && z < DepthFadeRange.y) {
		// Keep the shared FP16 depth bias at the receiver.
		PresetGI::Integrate(pixel, uv, z * 0.99920, normal, ao, luma, chroma);
#ifdef TEMPORAL_DENOISER
		PresetGI::Accumulate(pixel, ao, luma, chroma);
#endif
	}
	outAo[pixel] = ao;
#if !defined(HALF_RES) && !defined(QUARTER_RES)
	outAoResolved[pixel] = ResolveAO(ao);
#endif
	outY[pixel] = filterNaN(luma);
	outCoCg[pixel] = filterNaN(chroma);
}
