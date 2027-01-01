// Feed the shipped deferred pixel shader one known surface and read target 0.
#define BSDFPREPASS_PS_SOURCE
#define PSHADER
#define FO4CS_SUBSTRATE
#define main DrawSurface
#include "DFPrepass.hlsl"
#undef main

float4 main(float4 position : SV_Position) : SV_Target0
{
	PS_INPUT input = (PS_INPUT)0;
	input.position = position;
	input.tangent.x = input.bitangent.y = input.normal.z = 1;
	input.curr_pos_u.w = input.prev_pos_v.w = 0.5;
	input.isFrontFace = 1;
#if VC
	input.vertexColor = float4(0.5, 0.25, 1, 1);
#endif
#if defined(CUT_SURFACE)
	input.dismemberWeight.y = 1;
#endif
#if LANDSCAPE
	input.layerWeights = float4(0.5, 0.5, 0, 0);
#endif
	return DrawSurface(input).albedo;
}
