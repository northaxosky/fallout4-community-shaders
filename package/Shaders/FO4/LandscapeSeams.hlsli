#ifndef FO4_LANDSCAPE_SEAMS_HLSLI
#define FO4_LANDSCAPE_SEAMS_HLSLI

// Common/LandscapeSeams.hlsli; FO4: four engine layers and FO4 material maps.
namespace LandscapeSeams
{
	static const uint ExtraLayers = 2;

#if defined(FO4_LANDSCAPE_SEAMS)
	struct QuadData
	{
		float2 Origin;
		uint Valid;    // 0 on a quad without a blend: nothing is bound
		uint Records;  // TruePBR record ids, 16 bits per borrowed layer
		float4 Wetness[ExtraLayers];
	};

	static const float QuadSize = 2048.0;
	static const float GridCells = 16.0;

	Texture2DArray<float4> Weights : register(t104);
	StructuredBuffer<QuadData> Quad : register(t105);

	// Per borrowed layer: color, normal, _s, RMAOS.
	Texture2D<float4> Extras[ExtraLayers * 4] : register(t106);

	static QuadData Data;
	static float2 ExtraWeights = 0.0;

	float4 FetchSlice(int2 cell, float2 blend, int slice)
	{
		float4 w00 = Weights.Load(int4(cell, slice, 0));
		float4 w10 = Weights.Load(int4(cell + int2(1, 0), slice, 0));
		float4 w01 = Weights.Load(int4(cell + int2(0, 1), slice, 0));
		float4 w11 = Weights.Load(int4(cell + int2(1, 1), slice, 0));
		return lerp(lerp(w00, w10, blend.x), lerp(w01, w11, blend.x), blend.y);
	}

	// Replaces the vertex weights on quads that blend with a neighbor.
	void Load(float2 worldXY, inout float4 weights)
	{
		Data = Quad[0];
		[branch] if (Data.Valid != 0)
		{
			float2 grid = saturate((worldXY - Data.Origin) / QuadSize) * GridCells;
			float2 cellF = min(floor(grid), GridCells - 1.0);
			float2 blend = grid - cellF;
			weights = FetchSlice(int2(cellF), blend, 0);
			ExtraWeights = FetchSlice(int2(cellF), blend, 1).xy;
		}
	}

	float4 Wetness()
	{
		return max(Data.Wetness[0], 0.0) * ExtraWeights.x + max(Data.Wetness[1], 0.0) * ExtraWeights.y;
	}

	uint Record(uint layer)
	{
		return (Data.Records >> (layer * 16)) & 0xFFFF;
	}
#else
	static const float2 ExtraWeights = 0.0;
#endif
}
#endif
