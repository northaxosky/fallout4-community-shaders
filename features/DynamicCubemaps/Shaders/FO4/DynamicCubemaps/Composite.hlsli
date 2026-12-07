#ifndef DYNAMIC_CUBEMAPS_COMPOSITE_HLSLI
#define DYNAMIC_CUBEMAPS_COMPOSITE_HLSLI

namespace DynamicCubemaps
{
	// FO4: box-mipped twin of the reflections cube for native envmaps.
	TextureCube<float3> SharpReflectionsTexture : register(t41);
}

#endif
