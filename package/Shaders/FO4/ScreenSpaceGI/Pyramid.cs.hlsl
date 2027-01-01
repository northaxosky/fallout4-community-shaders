// Keep the shared 16 x 16 footprint and five UAVs. A partial group must
// extend the active rectangle, even if the allocation still holds a larger
// render from the last frame. Every lane reaches all three barriers.
#ifdef THREE_QUARTER_RES
#	include "FO4/ScreenSpaceGI/Grid.hlsli"
#else
#	include "ScreenSpaceGI/common.hlsli"
#endif

#if defined(SSGI_NORMALS)
#	include "Common/GBuffer.hlsli"
typedef float2 Value;
Texture2D<float2> Source : register(t0);

float2 EncodeSum(float3 sum, float2 fallback)
{
	return dot(sum, sum) > 1e-8 ? GBuffer::EncodeNormal(normalize(sum)) : fallback;
}

float2 ReadPixel(uint2 pixel)
{
	pixel = min(pixel, uint2(OUT_FRAME_DIM) - 1u);
#	if defined(THREE_QUARTER_RES)
	float2 position = (pixel + 0.5) * RCP_OUT_FRAME_DIM * FrameDim - 0.5;
	uint2 a = (uint2)max(floor(position), 0.0);
	uint2 b = min(a + 1u, uint2(FrameDim) - 1u);
	float2 f = frac(position);
#	elif defined(HALF_RES) || defined(QUARTER_RES)
	// Integer reductions use the four full-resolution taps around the centre.
	uint2 a = (pixel << RES_MIP) + ((1u << RES_MIP) / 2u - 1u);
	uint2 b = a + 1u;
	float2 f = 0.5;
#	else
	return Source[pixel];
#	endif
#	if defined(HALF_RES) || defined(QUARTER_RES)
	float2 first = Source[a];
	float3 top = lerp(GBuffer::DecodeNormal(first), GBuffer::DecodeNormal(Source[uint2(b.x, a.y)]), f.x);
	float3 bottom = lerp(GBuffer::DecodeNormal(Source[uint2(a.x, b.y)]), GBuffer::DecodeNormal(Source[b]), f.x);
	return EncodeSum(lerp(top, bottom, f.y), first);
#	endif
}

float2 Reduce(float2 a, float2 b, float2 c, float2 d)
{
	return EncodeSum(GBuffer::DecodeNormal(a) + GBuffer::DecodeNormal(b) + GBuffer::DecodeNormal(c) + GBuffer::DecodeNormal(d), a);
}
#else
#	if defined(SSGI_RADIANCE)
typedef float3 Value;
Texture2D<float3> Source : register(t0);
float3 ReadPixel(uint2 pixel)
{
	return Source[min(pixel, uint2(OUT_FRAME_DIM) - 1u)];
}
#	elif defined(SSGI_DEPTH) && defined(LINEAR_FILTER)
typedef float Value;
Texture2D<float> Source : register(t0);
float ReadPixel(uint2 pixel)
{
	float depth = Source[min(pixel, uint2(FrameDim) - 1u)];
	return max(ScreenToViewDepth(depth), 0.0);
}
#	else
#		error Missing GI pyramid input
#	endif

Value Reduce(Value a, Value b, Value c, Value d)
{
	return (a + b + c + d) * 0.25;
}
#endif

RWTexture2D<Value> Level0 : register(u0);
RWTexture2D<Value> Level1 : register(u1);
RWTexture2D<Value> Level2 : register(u2);
RWTexture2D<Value> Level3 : register(u3);
RWTexture2D<Value> Level4 : register(u4);

groupshared Value tile[64];

[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID, uint2 lane : SV_GroupThreadID, uint index : SV_GroupIndex) {
	uint2 p = id * 2;
	Value a = ReadPixel(p);
	Value b = ReadPixel(p + uint2(1, 0));
	Value c = ReadPixel(p + uint2(0, 1));
	Value d = ReadPixel(p + 1);
	Level0[p] = a;
	Level0[p + uint2(1, 0)] = b;
	Level0[p + uint2(0, 1)] = c;
	Level0[p + 1] = d;
	Value first = Reduce(a, b, c, d);
	Level1[id] = first;
	tile[index] = first;

	[unroll] for (uint level = 1; level <= 3; ++level)
	{
		GroupMemoryBarrierWithGroupSync();
		uint step = 1u << (level - 1u);
		if (all((lane & (2u * step - 1u)) == 0)) {
			Value result = Reduce(tile[index], tile[index + step], tile[index + 8 * step], tile[index + 9 * step]);
			tile[index] = result;
			uint2 dst = id >> level;
			if (level == 1)
				Level2[dst] = result;
			else if (level == 2)
				Level3[dst] = result;
			else
				Level4[dst] = result;
		}
	}
}
