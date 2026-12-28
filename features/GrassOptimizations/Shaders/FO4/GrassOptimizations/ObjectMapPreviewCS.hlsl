// SPDX-License-Identifier: GPL-3.0-only

// Display only, north up: red clips grass, blue brightens toward the land.

Texture2D<float> ObjectMap : register(t0);
RWTexture2D<float4> OutputTexture : register(u0);

static const float kShownHeight = 512.0;

[numthreads(8, 8, 1)] void main(uint3 dispatchThreadId : SV_DispatchThreadID) {
	uint2 mapSize;
	uint2 size;
	ObjectMap.GetDimensions(mapSize.x, mapSize.y);
	OutputTexture.GetDimensions(size.x, size.y);

	const uint2 texel = uint2(dispatchThreadId.x, size.y - 1 - dispatchThreadId.y) * mapSize / size;
	const float distance = ObjectMap.Load(int3(texel, 0));
	OutputTexture[dispatchThreadId.xy] = float4(distance < 0.0, 0.0, distance < 0.0 ? 0.0 : saturate(1.0 - distance / kShownHeight), 1.0);
}
