#ifndef FO4_SSGI_GRID
#define FO4_SSGI_GRID

// The shared reduced passes gather full-resolution radiance, motion and normals.
// At 3/4 there is no matching integer depth mip. Map each receiver's centre
// to mip zero, both here and during the depth-aware resolve.
#define HALF_RES
#include "ScreenSpaceGI/common.hlsli"

#undef RES_MIP
#undef READ_DEPTH
#undef OUT_FRAME_DIM
#undef RCP_OUT_FRAME_DIM
#undef OUT_FRAME_SCALE
#define RES_MIP 0
#define OUT_FRAME_DIM max(floor(FrameDim * 0.75), 1.0)
#define RCP_OUT_FRAME_DIM rcp(OUT_FRAME_DIM)
#define OUT_FRAME_SCALE (OUT_FRAME_DIM * RcpTexDim)
#define READ_DEPTH(tex, px) tex.Load(int3(ReceiverPixel(px), 0))

uint2 ReceiverPixel(uint2 pixel)
{
	uint2 size = uint2(FrameDim);
	return min(((2u * pixel + 1u) * size) / (2u * uint2(OUT_FRAME_DIM)), size - 1u);
}

#endif
