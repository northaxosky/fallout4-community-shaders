// SPDX-License-Identifier: GPL-3.0-only
#ifndef FO4_RAYTRACING_SCENE_COMPOSITE
#define FO4_RAYTRACING_SCENE_COMPOSITE

// Bindings shared by the shaders that merge a traced image into the scene color.
#include "FO4/Fog.hlsli"

Texture2D<float4> Traced : register(t0);
Texture2D<float4> Scene : register(t1);
Texture2D<float> WorldDepth : register(t2);  // World projection clip depth; 1 is sky
RWTexture2D<float4> Output : register(u0);

cbuffer PassCB : register(b0)
{
	uint2 TraceExtent;
	uint FogEnabled;
	uint Pad;
	row_major float4x4 ClipToCameraRelative;  // Inverse unjittered view-projection, row vectors
	float4 CameraRelative;                    // xyz: camera origin minus PosAdjust; w: PosAdjust.z
	FO4Fog::Params Fog;
};

// The fog inputs of a pixel that is not sky. toPoint: camera to surface; height: world Z.
void GetFogPoint(uint2 a_pixel, float a_depth, out float3 a_toPoint, out float a_height)
{
	const float2 uv = (float2(a_pixel) + 0.5) / float2(TraceExtent);
	const float4 relative = mul(float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, a_depth, 1.0), ClipToCameraRelative);
	const float3 position = relative.xyz / relative.w;
	a_toPoint = position - CameraRelative.xyz;
	a_height = position.z + CameraRelative.w;
}
#endif
