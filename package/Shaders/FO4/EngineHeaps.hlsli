// SPDX-License-Identifier: GPL-3.0-only

#ifndef __ENGINE_HEAPS_DEPENDENCY_HLSL__
#define __ENGINE_HEAPS_DEPENDENCY_HLSL__

// The engine's shared geometry heaps, bound by EngineHeaps.h CopyRaw.
ByteAddressBuffer Heap0 : register(t0);
ByteAddressBuffer Heap1 : register(t1);
ByteAddressBuffer Heap2 : register(t2);
ByteAddressBuffer Heap3 : register(t3);
ByteAddressBuffer Heap4 : register(t4);
ByteAddressBuffer Heap5 : register(t5);
ByteAddressBuffer Heap6 : register(t6);
ByteAddressBuffer Heap7 : register(t7);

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

uint4 HeapLoad4(uint heap, uint address)
{
	HEAP_SWITCH(Load4(address))
}

#endif
