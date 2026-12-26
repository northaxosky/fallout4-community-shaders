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

	void Integrate(uint2 pixel, float2 uv, float z, float3 normal, out float ao, out float4 luma, out float2 chroma)
	{
		const float3 origin = ScreenToViewPosition(uv, z);
		const float3 eye = normalize(-origin);
#ifdef TEMPORAL_DENOISER
		const float2 noise = SpatioTemporalNoise(pixel, SharedData::FrameCountAlwaysActive);
#else
		const float2 noise = SpatioTemporalNoise(pixel, SharedData::FrameCount);
#endif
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
					float depth = srcWorkingDepth.SampleLevel(samplerPointClamp, sampleUV * frameScale, mip);
					float3 delta = ScreenToViewPosition(sampleUV, depth) - origin;
					float d2 = max(dot(delta, delta), EPSILON_LENGTH_SQ);
					float invDistance = rsqrt(d2);
					float front = ACosClamped(dot(delta, eye) * invDistance);
					bool occluder = step < NumSteps && d2 < occlusionRadius * occlusionRadius;
					if (occluder && ScreenSpaceGI::RejectSelf && dot(delta - eye * Thickness, normal) <= 0.0) {
						// A wall can cross the receiver plane without belonging to the receiver.
						// Only reject a crossing slab if its normal faces the same hemisphere.
						float level = max(mip - depthBias, 0.0);
						float3 surface = GBuffer::DecodeNormal(srcNormal.SampleLevel(samplerPointClamp, sampleUV * OUT_FRAME_SCALE, level));
						occluder = dot(surface, normal) <= 0.0;
					}
					if (occluder) {
						float back = ACosClamped(HorizonCosBack(delta, eye, Thickness));
						uint mask = Sectors(front, back, side, tilt);
						// Near-to-far traversal assigns coincident sectors to the first hit.
						coverage += countbits(mask & ~blocked) * saturate(1.0 - d2 * invDistance * invRadius);
						blocked |= mask;
					}
#ifdef GI
					// Keep the shared diffuse transport radius independent of AO.
					if (step < NumSteps && offset >= local)
						continue;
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
						float2 coords = sampleUV * OUT_FRAME_SCALE;
						float3 source = GBuffer::DecodeNormal(srcNormal.SampleLevel(samplerPointClamp, coords, level));
						if (dot(origin + delta, source) > 0.0)
							source = -source;
						float3 ray = delta * invDistance;
						// The visible arc already accounts for the emitting footprint.
						// Evaluate incidence at the middle of the clipped arc in solid angle.
						float axis = 0.5 * (bounds.x + bounds.y);
						float3 radial = ray - eye * dot(ray, eye);
						float3 mid = axis * eye + radial * sqrt(saturate(1.0 - axis * axis) / max(dot(radial, radial), EPSILON_LENGTH_SQ));
						float cosine = saturate(dot(normal, mid));
						if (cosine > 0.0 && dot(source, ray) < 0.0) {
							float boost = 1.0 + GIDistanceCompensation * smoothstep(0.0, max(GICompensationMaxDist, EPSILON_DIVISION), offset / radius * EffectRadius);
							float3 light = srcRadiance.SampleLevel(samplerPointClamp, coords, level) * max(0.0, boost * hits * cosine);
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
