#ifndef FO4_TRUE_PBR_GLINT_HLSLI
#define FO4_TRUE_PBR_GLINT_HLSLI

#include "Common/Glints/Glints2023.hlsli"

// FO4: only the prepass has UVs, so it picks the cell the lights sample.
namespace TruePBRGlint
{
	struct Cell
	{
		float2 slopeOffset;
		float roughness;
		float count;
	};

	// PBR.hlsli:24-36; a_parameters keeps upstream's inverted density.
	float LogDensity(float4 a_parameters)
	{
		return clamp(40.0 - a_parameters.y, 1.0, 40.0);
	}

	// Lighting.hlsl:1370 and PBR.hlsli:38-39, then Glints2023's per-pixel half.
	Cell SelectCell(uint2 a_pixel, float2 a_uv, float4 a_parameters)
	{
		const float screenNoise = Random::InterleavedGradientNoise(a_pixel + 0.5, SharedData::FrameCount);
		const float glintNoise = Random::R1Modified(float(SharedData::FrameCount), (Random::pcg2d(a_pixel) / 4294967296.0).x);
		Glints::GlintCachedVars vars;
		Glints::PrecomputeGlints(glintNoise, a_uv, ddx(a_uv), ddy(a_uv), max(1.0, a_parameters.x), vars);

		const float2x2 gridToSkewedGrid = float2x2(1.0, -0.57735027, 0.0, 1.15470054);
		const float2 skewedCoord = mul(gridToSkewedGrid, vars.uv);
		const int2 baseId = int2(floor(skewedCoord));
		float3 temp = float3(frac(skewedCoord), 0.0);
		temp.z = 1.0 - temp.x - temp.y;
		const float s = step(0.0, -temp.z);
		const float s2 = 2.0 * s - 1.0;
		const float2 weights = float2(-temp.z * s2, s - temp.y * s2);
		const int2 selected = baseId + (screenNoise < weights.x                ? int2(s, s) :
										   screenNoise < weights.x + weights.y ? int2(s, 1.0 - s) :
																				 int2(1.0 - s, s));
		const float3 random = Random::pcg3d(uint3(selected + 2147483648, vars.gridSeed)) / 4294967296.0;
		const float logDensity = clamp(Glints::sampleNormalDistribution(random.x, LogDensity(a_parameters), clamp(a_parameters.w, 0.0, 5.0)), 0.0, 50.0);

		Cell cell;
		cell.slopeOffset = random.yz;
		cell.roughness = clamp(a_parameters.z, 0.005, 0.3);
		cell.count = max(1e-8, vars.footprintArea * exp(logDensity));
		return cell;
	}

	// Glints2023's per-light half: H is in tangent space.
	float SampleNDF(Cell a_cell, float3 a_H, float a_targetNDF, float a_maxNDF)
	{
		float4 randB, randG;
		float2 slopeLerp;
		Glints::CustomRand4Texture(a_cell.roughness, a_H.xy, a_cell.slopeOffset, randB, randG, slopeLerp);

		const float hitProba = a_cell.roughness * (a_targetNDF / a_maxNDF);
		const float oneHitProba = 1.0 - pow(abs(1.0 - hitProba), a_cell.count);
		const float mean = (a_cell.count - 1.0) * hitProba;
		const float deviation = sqrt((a_cell.count - 1.0) * hitProba * (1.0 - hitProba));
		const float smoothWidth = 0.1 * clamp(oneHitProba * 10, 0.0, 1.0) * clamp((1.0 - oneHitProba) * 10, 0.0, 1.0);
		const float hits = Glints::GenerateAngularBinomialValueForSurfaceCell(randB, randG, slopeLerp, oneHitProba, smoothWidth, mean, deviation, a_cell.count);
		return min(hits / a_cell.count * (1.0 / a_cell.roughness), 60) * a_maxNDF;
	}

	static const float2 LogRoughnessRange = float2(-7.643856, -1.736966);  // log2 of 0.005, 0.3
	static const float2 LogCountRange = float2(-16.0, 28.0);

	float EncodeLog(float a_value, float2 a_range)
	{
		return saturate((log2(a_value) - a_range.x) / (a_range.y - a_range.x));
	}

	float DecodeLog(float a_stored, float2 a_range)
	{
		return exp2(lerp(a_range.x, a_range.y, a_stored));
	}

	// A thin surface's face normal fills XY, so Z packs both offsets.
	float4 Encode(Cell a_cell, bool a_thin, float2 a_faceNormal)
	{
		const uint2 offset = uint2(a_cell.slopeOffset * 16.0) & 15;
		const float count = EncodeLog(a_cell.count, LogCountRange);
		return a_thin ? float4(a_faceNormal, (offset.x * 16 + offset.y) / 255.0, count) :
		                float4(a_cell.slopeOffset, EncodeLog(a_cell.roughness, LogRoughnessRange), count);
	}

	Cell Decode(float4 a_stored, bool a_thin, float a_recordRoughness)
	{
		const uint packedOffset = uint(round(a_stored.z * 255.0));
		Cell cell;
		cell.slopeOffset = a_thin ? float2(packedOffset >> 4, packedOffset & 15) / 16.0 : a_stored.xy;
		cell.roughness = a_thin ? clamp(a_recordRoughness, 0.005, 0.3) : DecodeLog(a_stored.z, LogRoughnessRange);
		cell.count = DecodeLog(a_stored.w, LogCountRange);
		return cell;
	}

	// Rows are an orthonormal basis whose last axis is the unit normal.
	float3x3 Basis(float3 a_normal)
	{
		const float s = a_normal.z >= 0.0 ? 1.0 : -1.0;
		const float a = -1.0 / (s + a_normal.z);
		const float b = a_normal.x * a_normal.y * a;
		const float3 tangent = float3(1.0 + s * a_normal.x * a_normal.x * a, s * b, -s * a_normal.x);
		const float3 bitangent = float3(b, s + a_normal.y * a_normal.y * a, -a_normal.y);
		return float3x3(tangent, bitangent, a_normal);
	}

	// Rows are view-space axes fixed to the world, so glints ignore the camera.
	float3x3 Frame(float3 a_normalView)
	{
		const float3x3 basis = Basis(normalize(FrameBuffer::ViewToWorld(a_normalView, false)));
		return float3x3(FrameBuffer::WorldToView(basis[0], false), FrameBuffer::WorldToView(basis[1], false), a_normalView);
	}
}
#endif
