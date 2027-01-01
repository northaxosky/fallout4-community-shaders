#include "FO4/ScreenSpaceGI/Preset.cs.hlsl"

// Probe the last half pixel inside a cropped viewport.
[numthreads(1, 1, 1)] void ProbeEdge(uint2 pixel : SV_DispatchThreadID) {
	float2 frameScale = FrameDim * RcpTexDim;
	float2 uv = PresetGI::PointUV(0.9995, OUT_FRAME_DIM, OUT_FRAME_SCALE, 0.0, 4u);
	outY[pixel] = float4(srcRadiance.SampleLevel(samplerPointClamp, uv, 0.0), 1.0);
}
