// SPDX-License-Identifier: GPL-3.0-only

// Utility VS occlusion depth from the heaps; ALPHA_TEST adds UV and alpha.

cbuffer PerFrame : register(b12)
{
	row_major float4x4 CameraView;
	float4 PerFrameReserved4[4];
	row_major float4x4 CameraViewProj;
	float4 PerFrameReserved12[23];
	float3 CameraPosAdjust;
}

cbuffer Draw : register(b0)
{
	uint ChunkBase;
}

// Mirrors OccluderBatch.cpp Record.
struct Record
{
	float4 World[4];
	uint VertexOffset;
	uint IndexOffset;
	uint SlotOffset;
	uint Heaps;  // vertex | index << 4 | slot << 8 | half position << 12
	uint Stride;
	uint IndexCount;
	uint TrianglesPerSlot;
	uint InstanceBase;
};

struct MergedInstance
{
	float4 Row0;
	float4 Row1;
	float4 Row2;
	float4 PositionScale;
	float4 Unused;
};

ByteAddressBuffer Heap0 : register(t0);
ByteAddressBuffer Heap1 : register(t1);
ByteAddressBuffer Heap2 : register(t2);
ByteAddressBuffer Heap3 : register(t3);
ByteAddressBuffer Heap4 : register(t4);
ByteAddressBuffer Heap5 : register(t5);
ByteAddressBuffer Heap6 : register(t6);
ByteAddressBuffer Heap7 : register(t7);
StructuredBuffer<MergedInstance> Instances : register(t8);
StructuredBuffer<uint2> Chunks : register(t9);
StructuredBuffer<Record> Records : register(t10);

#ifdef ALPHA_TEST
// Mirrors OccluderBatch.h BatchAlphaRecord.
struct AlphaRecord
{
	float4 UvTransform;  // TexCoordOffset: offset xy, scale zw
	float AlphaRef;
	uint Flags;  // 1: vertex-colour alpha
	uint UvOffset;
	uint ColorOffset;
};
StructuredBuffer<AlphaRecord> AlphaRecords : register(t11);
// The heaps again, typed so colours convert as the input assembler does.
Buffer<float4> HeapColor0 : register(t20);
Buffer<float4> HeapColor1 : register(t21);
Buffer<float4> HeapColor2 : register(t22);
Buffer<float4> HeapColor3 : register(t23);
Buffer<float4> HeapColor4 : register(t24);
Buffer<float4> HeapColor5 : register(t25);
Buffer<float4> HeapColor6 : register(t26);
Buffer<float4> HeapColor7 : register(t27);

float HeapColorAlpha(uint heap, uint address)
{
	uint element = address / 4;
	switch (heap) {
	case 0:
		return HeapColor0.Load(element).w;
	case 1:
		return HeapColor1.Load(element).w;
	case 2:
		return HeapColor2.Load(element).w;
	case 3:
		return HeapColor3.Load(element).w;
	case 4:
		return HeapColor4.Load(element).w;
	case 5:
		return HeapColor5.Load(element).w;
	case 6:
		return HeapColor6.Load(element).w;
	default:
		return HeapColor7.Load(element).w;
	}
}

struct VS_OUTPUT
{
	float4 Position: SV_Position;
	float2 TexCoord: TEXCOORD0;
	float VertexAlpha: TEXCOORD1;
	nointerpolation float AlphaRef: TEXCOORD2;
	nointerpolation uint Flags: TEXCOORD3;
};
#endif

// SM 5.0 cannot index a resource array, so each load switches on the heap.
#define HEAP_SWITCH(call)  \
	switch (heap) {        \
	case 0:                \
		return Heap0.call; \
	case 1:                \
		return Heap1.call; \
	case 2:                \
		return Heap2.call; \
	case 3:                \
		return Heap3.call; \
	case 4:                \
		return Heap4.call; \
	case 5:                \
		return Heap5.call; \
	case 6:                \
		return Heap6.call; \
	default:               \
		return Heap7.call; \
	}

uint HeapLoad(uint heap, uint address){
	HEAP_SWITCH(Load(address))
}

uint2 HeapLoad2(uint heap, uint address){
	HEAP_SWITCH(Load2(address))
}

uint3 HeapLoad3(uint heap, uint address){
	HEAP_SWITCH(Load3(address))
}

// Two u16 per word, as the engine reads them.
uint LoadU16(uint heap, uint base, uint index)
{
	uint packed = HeapLoad(heap, base + 2 * index - 2 * (index & 1));
	return (index & 1) ? (packed >> 16) : (packed & 0xffff);
}

#ifdef ALPHA_TEST
VS_OUTPUT main(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
#else
float4 main(uint vertex : SV_VertexID, uint instance : SV_InstanceID) : SV_Position
#endif
{
#ifdef ALPHA_TEST
	VS_OUTPUT output = (VS_OUTPUT)0;
#	define RETURN_POSITION(p) \
		output.Position = p;   \
		return output;
#else
#	define RETURN_POSITION(p) return p;
#endif
	uint2 chunk = Chunks[ChunkBase + instance];
	Record record = Records[chunk.x];
	uint index = chunk.y + vertex;
	// Whole triangles past the end collapse to one point and rasterize nothing.
	if (index >= record.IndexCount) {
		RETURN_POSITION(float4(0.0, 0.0, 0.0, 1.0))
	}

	uint vertexHeap = record.Heaps & 0xf;
	uint indexHeap = (record.Heaps >> 4) & 0xf;

#ifdef MERGE_INSTANCED
	uint slotHeap = (record.Heaps >> 8) & 0xf;
	uint mergedVertex = LoadU16(indexHeap, record.IndexOffset, index);
	uint vertexAddress = record.VertexOffset + mergedVertex * record.Stride;
	uint2 packedPosition = HeapLoad2(vertexHeap, vertexAddress);
	float3 localPosition = float3(
		f16tof32(packedPosition.x),
		f16tof32(packedPosition.x >> 16),
		f16tof32(packedPosition.y));

	uint instanceSlot = index / (record.TrianglesPerSlot * 3);
	uint mergedInstance = LoadU16(slotHeap, record.SlotOffset, instanceSlot);

	MergedInstance instanceTransform = Instances[record.InstanceBase + mergedInstance];
	float3 instancePosition = float3(
		dot(localPosition, float3(instanceTransform.Row0.x, instanceTransform.Row1.x, instanceTransform.Row2.x)),
		dot(localPosition, float3(instanceTransform.Row0.y, instanceTransform.Row1.y, instanceTransform.Row2.y)),
		dot(localPosition, float3(instanceTransform.Row0.z, instanceTransform.Row1.z, instanceTransform.Row2.z)));
	float4 position = float4(
		instanceTransform.PositionScale.w * instancePosition + instanceTransform.PositionScale.xyz,
		1.0);
#else
	uint vertexIndex = LoadU16(indexHeap, record.IndexOffset, index);
	uint vertexAddress = record.VertexOffset + vertexIndex * record.Stride;
	float3 localPosition;
	if (record.Heaps & 0x1000) {
		uint2 packedPosition = HeapLoad2(vertexHeap, vertexAddress);
		localPosition = float3(
			f16tof32(packedPosition.x),
			f16tof32(packedPosition.x >> 16),
			f16tof32(packedPosition.y));
	} else {
		localPosition = asfloat(HeapLoad3(vertexHeap, vertexAddress));
	}
	float4 position = float4(localPosition, 1.0);
#endif

	float4x4 world = float4x4(record.World[0], record.World[1], record.World[2], record.World[3]);
	world[0].w -= CameraPosAdjust.x;
	world[1].w -= CameraPosAdjust.y;
	world[2].w -= CameraPosAdjust.z;

	float4x4 worldViewProj = mul(CameraViewProj, world);
	float4 clip = mul(worldViewProj, position);
	clip.z = max(clip.z, 0.0);

#ifdef ALPHA_TEST
	// Utility VS: uv * TexCoordOffset.zw + TexCoordOffset.xy; colour alpha to PS.
	AlphaRecord alpha = AlphaRecords[chunk.x];
	uint packedTexCoord = HeapLoad(vertexHeap, vertexAddress + alpha.UvOffset);
	float2 uv = float2(f16tof32(packedTexCoord), f16tof32(packedTexCoord >> 16));
	output.TexCoord = uv * alpha.UvTransform.zw + alpha.UvTransform.xy;
	output.VertexAlpha = 1.0;
	if (alpha.Flags & 1) {
#	ifdef MERGE_INSTANCED
		uint packedColor = HeapLoad(vertexHeap, vertexAddress + alpha.ColorOffset);
		output.VertexAlpha = (packedColor >> 24) / 255.0;
#	else
		output.VertexAlpha = HeapColorAlpha(vertexHeap, vertexAddress + alpha.ColorOffset);
#	endif
	}
	output.AlphaRef = alpha.AlphaRef;
	output.Flags = alpha.Flags;
#endif
	RETURN_POSITION(clip)
}
