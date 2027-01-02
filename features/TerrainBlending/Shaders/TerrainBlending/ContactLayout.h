#ifndef CONTACT_LAYOUT_H
#define CONTACT_LAYOUT_H

#ifdef __cplusplus
#	include <cmath>
#	include <cstdint>
#endif

// The land quads and the contact mask that names them.
namespace ContactLayout
{
#ifdef __cplusplus
	using uint = std::uint32_t;
	using std::round;
#endif

	static const uint QuadCells = 16;
	static const uint CellSize = 128;
	static const uint QuadSize = QuadCells * CellSize;
	// Vertices along a quad's edge, and the bytes of each.
	static const uint Side = QuadCells + 1;
	static const uint Stride = 32;
	static const uint QuadBytes = Side * Side * Stride;
	// Four quads meet at a corner; loose bounds admit the ring around them.
	static const uint MaxQuads = 16;
	// Ground covers an object up to this height, and a smaller mesh whole.
	static const float Band = 12.0f;
	static const float MinRadius = Band * 2.0f;
	// Land beyond it reaches no blended pixel.
	static const uint FadeEnd = 2048;

	// The contact mask names a quad by depth; 0 is no contact.
	inline float MaskDepth(uint a_quad) { return float(a_quad + 1) / 32.0f; }
	inline uint QuadOf(float a_depth) { return uint(round(a_depth * 32.0f)) - 1; }
}
#endif
