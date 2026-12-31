#ifndef FO4_PREPASS_LANE_H
#define FO4_PREPASS_LANE_H

#ifdef __cplusplus
#	include <cstdint>
#endif

// cb2 pad lane: .x flags, .y record, .z emissive or canopy, .w textures, actor.
namespace PrepassLaneTexture
{
#ifdef __cplusplus
	inline constexpr std::uint32_t
#else
	static const uint
#endif
		// Record texture i: bit 1 << i of .w, pixel slot FirstSlot + i.
		FirstSlot = 4,
		// Gradient remap samples its palette at t5; PBR draws have no face detail.
		GradientFeatures0Slot = 8,
		Displacement = 1,
		Features0 = 2,
		Features1 = 4,
		Emissive = 8;
}

namespace PrepassLaneActor
{
#ifdef __cplusplus
	inline constexpr std::uint32_t
#else
	static const uint
#endif
		// The upper half of .w: the owning actor's slot, 0 for none.
		SlotShift = 16;
}

namespace PrepassLaneFlag
{
#ifdef __cplusplus
	inline constexpr std::uint32_t
#else
	static const uint
#endif
		ObjectLOD = 1,
		TerrainVariation = 2,
		ExtendedMaterials = 4,
		HumanSkin = 8,
		// Set by the lane: the draw's blend writes its class into MRT3 alpha.
		BlendedClass = 16,
		// A face whose race has a body the game does not mark as skin.
		FaceOnlySkin = 32,
		GroundContact = 64;
}

// Landscape lane, SpecularParam2.zw: 16 bits per layer, layer 2i low in .z.
namespace PrepassLandscapeLane
{
#ifdef __cplusplus
	inline constexpr std::uint32_t
#else
	static const uint
#endif
		LayerCount = 4,
		// The engine's _s slot of layer 0; a tagged layer's RMAOS replaces it.
		FirstMaterialSlot = 8,
		IdMask = 0x7FFF,
		// The layer's displacement is bound at its landscape displacement slot.
		DisplacementBit = 0x8000;
}
#endif
