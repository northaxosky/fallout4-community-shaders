#ifndef FO4_TERRAIN_PARALLAX
#define FO4_TERRAIN_PARALLAX

// FO4: no terrain virtual texture; trace and shadow read the layers directly.
namespace ExtendedMaterials
{
	namespace FO4Terrain
	{
		struct Surface
		{
			EMLandscapeInput input;
			DisplacementParams params[EM_TERRAIN_LAYERS];
			StochasticOffsets sharedOffset;
			TerrainHeightBlend blend;
			float4 w1;
			float2 w2;
			float heightRange;                   // raw heights span +-heightRange / 2
			float mipLevels[EM_TERRAIN_LAYERS];  // coarsened until the view ray fits the samples
			float texelUV;
			float hitHeight;  // normalized height of the view hit, 0 without one
		};

		// Normalized height, 0 to 1 over heightRange.
		float SampleHeight(Surface surface, float2 uv)
		{
			float weights[EM_TERRAIN_LAYERS];
			return GetTerrainHeightPrepared(0.0, surface.input, uv, surface.mipLevels, surface.params, surface.blend, surface.w1, surface.w2, surface.sharedOffset, weights) * rcp(surface.heightRange) + 0.5;
		}

		// ExtendedMaterials::TraceTerrainParallax over the layers.
		float Trace(Surface surface, float2 start, float2 delta, float noise)
		{
			const float texels = length(delta) * rcp(surface.texelUV);
			float s;
			[branch] if (texels < 1.0)
			{
				s = saturate(1.0 - SampleHeight(surface, start + delta * 0.5));
			}
			else
			{
				const uint samples = (uint)clamp(ceil(texels * rcp(TerrainTraceStride)), 2.0, TerrainTraceSamples);
				const uint bisections = (uint)clamp(ceil(log2(texels * rcp((float)samples) * 2.0)), 0.0, (float)ParallaxTraceBisections);
				float sLo = 0.0;
				float fLo = -1.0;
				float sHi = 1.0;
				float fHi = 0.0;
				[loop] for (uint k = 1; k <= samples; k++)
				{
					const float sk = (k - noise) * rcp((float)samples);
					const float fk = SampleHeight(surface, start + delta * sk) - (1.0 - sk);
					[branch] if (fk >= 0.0)
					{
						sHi = sk;
						fHi = fk;
						break;
					}
					sLo = sk;
					fLo = fk;
				}
				[loop] for (uint j = 0; j < bisections; j++)
				{
					const float sMid = 0.5 * (sLo + sHi);
					const float fMid = SampleHeight(surface, start + delta * sMid) - (1.0 - sMid);
					[flatten] if (fMid >= 0.0)
					{
						sHi = sMid;
						fHi = fMid;
					}
					else
					{
						sLo = sMid;
						fLo = fMid;
					}
				}
				s = lerp(sLo, sHi, saturate(-fLo * rcp(max(fHi - fLo, 1e-6))));
			}
			return s;
		}

		// ExtendedMaterials::GetParallaxCoords for the landscape.
		float2 GetParallaxCoords(EMLandscapeInput input, float distance, float2 coords, float mipLevels[EM_TERRAIN_LAYERS], float maxTexDim, float3 viewDir, float3x3 tbn, float noise, DisplacementParams params[EM_TERRAIN_LAYERS], StochasticOffsets sharedOffset, out Surface surface, out float2 surfaceHeight, inout float weights[EM_TERRAIN_LAYERS])
		{
			const float nearBlendToFar = smoothstep(1024.0 * 1024.0, 2048.0 * 2048.0, distance * distance);
			const float blendFactor = SharedData::extendedMaterialSettings.EnableHeightBlending ? sqrt(saturate(1 - nearBlendToFar)) : 0;
			surface.input = input;
			surface.params = params;
			surface.sharedOffset = sharedOffset;
			surface.w1 = lerp(input.LandBlendWeights1, smoothstep(0, 1, input.LandBlendWeights1), blendFactor);
			surface.w2 = 0.0;
			surface.blend = PrepareTerrainHeightBlend(blendFactor, surface.w1, surface.w2, params);
			// FO4: layers without a height map have HeightScale 0, so the range varies.
			surface.heightRange = 0.0;
			[unroll] for (uint i = 0; i < 4; i++)
				surface.heightRange = max(surface.heightRange, surface.w1[i] > 0.01 ? params[i].HeightScale : 0.0);
			surface.heightRange = max(surface.heightRange, 1e-4);

			float3 viewDirTS = normalize(mul(tbn, viewDir));
			viewDirTS.xy /= viewDirTS.z * 0.7 + 0.3 + params[0].FlattenAmount;
			const float maxHeight = 0.1 * surface.heightRange;
			const float2 start = coords + viewDirTS.xy * (0.5 * maxHeight);
			const float2 delta = -viewDirTS.xy * maxHeight;

			const float rayTexels = length(delta) * maxTexDim * exp2(-mipLevels[0]);
			const float coarsen = max(ceil(log2(max(rayTexels, 1.0) / (TerrainTraceStride * TerrainTraceSamples))), 0.0);
			[unroll] for (uint j = 0; j < EM_TERRAIN_LAYERS; j++)
				surface.mipLevels[j] = mipLevels[j] + coarsen;
			surface.texelUV = exp2(surface.mipLevels[0]) * rcp(maxTexDim);
			surface.hitHeight = 0.0;
			surfaceHeight = float2(0.5, 0.0);

			float2 result = coords;
			[branch] if (nearBlendToFar < 1.0)
			{
				const float s = Trace(surface, start, delta, noise);
				const float fade = nearBlendToFar * nearBlendToFar;
				surface.hitHeight = fade <= 0.0 ? 1.0 - s : 0.0;
				surfaceHeight = float2(saturate(1.0 - s), (1.0 - fade) * smoothstep(0.0, 0.01, surface.heightRange));
				result = lerp(start + delta * s, coords, fade);
				GetTerrainHeightPrepared(noise, input, result, mipLevels, params, surface.blend, surface.w1, surface.w2, sharedOffset, weights);
			}
			return result;
		}

		// ExtendedMaterials::TerrainParallaxSoftShadow with the directional tap budget.
		float GetDirectionalShadow(Surface surface, float2 coords, float3 lightDirection, float quality, float noise)
		{
			const float h0 = max(SampleHeight(surface, coords), surface.hitHeight);
			const ParallaxShadowRay ray = MakeParallaxShadowRay(lightDirection, 0.1 * surface.heightRange, h0, 1.0, surface.texelUV);
			const uint taps = min(min(ParallaxShadowIterations(quality), TerrainShadowTaps), (uint)max(2.0, ceil(ray.riseMax * length(ray.uvPerRise) * rcp(surface.texelUV * TerrainTraceStride))));
			float visibility = 1.0;
			[loop] for (uint k = 0; ray.riseMax > 1e-4 && k < taps; k++)
			{
				const float t = (k + noise) * rcp((float)taps) * ray.riseMax;
				visibility = min(visibility, ParallaxShadowTapVisibility(ray, h0, t, SampleHeight(surface, coords + ray.uvPerRise * t)));
				[branch] if (visibility <= 0.0) break;
			}
			return ParallaxShadowFinish(visibility);
		}
	}
}
#endif
