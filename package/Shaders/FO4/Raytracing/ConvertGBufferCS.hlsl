// SPDX-License-Identifier: GPL-3.0-only
// Converts the game's G-buffer into the material inputs CERT's global illumination reads.
#include "FO4/GBuffer.hlsli"
#include "FO4/GBufferViews.hlsli"

Texture2D<float4> Albedo : register(t0);    // MRT0: linear albedo
Texture2D<float2> Normal : register(t1);    // MRT1: sphere-mapped view normal
Texture2D<float4> Material : register(t2);  // MRT3: glossiness, specular, specular power, material class
RWTexture2D<float3> AlbedoOut : register(u0);
RWTexture2D<float4> NormalRoughnessOut : register(u1);  // World normal, linear roughness

cbuffer ConvertCB : register(b0)
{
	float4 ViewToWorld[3];
	uint2 Extent;
	uint2 Pad;
};

// Stands in for the glossiness opaque hair lacks.
static const float HairRoughness = 0.2;

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	if (any(pixel >= Extent))
		return;

	const float3 normalVS = FO4GBuffer::DecodeViewNormal(Normal[pixel]);
	const float3 normalWS = float3(
		dot(ViewToWorld[0].xyz, normalVS),
		dot(ViewToWorld[1].xyz, normalVS),
		dot(ViewToWorld[2].xyz, normalVS));

	const float4 material = Material[pixel];
	// Opaque hair (class 1) stores its strand direction where other materials store glossiness.
	const bool hair = FO4GBufferViews::IsHair(material.w);

	AlbedoOut[pixel] = Albedo[pixel].rgb;
	// The same roughness CERT's Fallout 4 materials derive from the spec map.
	NormalRoughnessOut[pixel] = float4(normalize(normalWS), hair ? HairRoughness : 1.0 - saturate(material.x));
}
