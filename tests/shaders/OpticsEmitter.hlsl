// The full BuildWaveTail faults in the WARP worker even with an empty
// source mask. PointEmitter handles fields with the production step of one.
// Keep the original evaluator and indirect tile list on the software device.
#include "PostProcessing/PhysicalLensImaging/diffraction_tail.cs.hlsl"
[numthreads(8, 8, 1)] void PointEmitter(uint3 group : SV_GroupID, uint3 lane : SV_GroupThreadID) {
	uint work = group.x + group.z * 65535;
	if (work >= TailDispatch.Load(12) || TailDispatch.Load(4) != 12)
		return;
	uint tile = TailWorkTiles[work], columns = (WaveImageSize.x + 15) / 16;
	uint2 base = uint2(tile % columns, tile / columns) * 16;
	uint2 pixel = base + uint2(group.y & 1, (group.y >> 1) & 1) * 8 + lane.xy;
	uint mask = TailTiles[tile] & 0xffff, band = group.y / 4;
	if (mask != 0 && all(pixel < WaveImageSize))
		TailRadiance[uint3(pixel, band)] = TailAt(float2(pixel) + .5, band, mask);
}

	// Compile the production packed path on its own to avoid the combined entry.
	[numthreads(8, 8, 1)] void BroadEmitter(uint3 group : SV_GroupID, uint lane : SV_GroupIndex)
{
	PackedWaveTail(group, lane);
}
