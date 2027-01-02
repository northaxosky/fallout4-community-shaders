#ifndef FO4_TERRAIN_SHADOWS_LOD_DEPTH
#define FO4_TERRAIN_SHADOWS_LOD_DEPTH

#include "Common/FrameBuffer.hlsli"

namespace TerrainLodDepth
{
	// FO4: D24 locates a 32-step interval; the mesh supplies the fraction.
	float DepthIntervals(float viewZ)
	{
		return -FrameBuffer::CameraProj._34 * 524288.0 / viewZ;
	}

	// G 1-32 avoids skin and ground contact. B 255 means no material data.
	static const float Levels = 32.0 * 255.0;

	float2 Encode(float viewZ)
	{
		float code = floor(frac(DepthIntervals(viewZ)) * Levels);
		float high = floor(code / 255.0);
		return float2(high + 1.0, code - high * 255.0) / 255.0;
	}

#ifdef TERRAIN_SHADOWS
	float3 Receiver(float3 viewPosition, float2 pixelPosition, float materialClass)
	{
		[branch] if (materialClass != 1.0 || viewPosition.z <= 0.0 || !SharedData::terraOccSettings.EnableTerrainShadow) return viewPosition;
		float2 bytes = round(FO4GBufferViews::Aux.Load(int3(pixelPosition, 0)).gb * 255.0);
		[branch] if (bytes.x < 1.0 || bytes.x > 32.0 || bytes.y == 255.0) return viewPosition;

		// Choose the nearest interval across the wrap, keeping the jittered ray.
		float fraction = ((bytes.x - 1.0) * 255.0 + bytes.y + 0.5) / Levels;
		float coarse = DepthIntervals(viewPosition.z);
		float preciseDepth = round(coarse - fraction) + fraction;
		return viewPosition * (coarse / preciseDepth);
	}
#endif
}
#endif
