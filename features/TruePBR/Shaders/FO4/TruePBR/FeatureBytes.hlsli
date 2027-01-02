#ifndef FO4_TRUE_PBR_FEATURE_BYTES_HLSLI
#define FO4_TRUE_PBR_FEATURE_BYTES_HLSLI

#include "FO4/GBuffer.hlsli"
#include "FO4/TruePBR/Record.h"

// FO4: 8 unused G-buffer bytes hold 1 - sample, so a missing map writes 0.
namespace TruePBRFeatureBytes
{
	struct Samples
	{
		float4 features0;  // RGB gamma encoded
		// Fuzz RGB, coat or thin view normal XY, or TruePBRGlint::Encode.
		float4 features1;
	};

	// Fuzz bars coats and glints, so features0 is free without subsurface.
	void StoreFuzz(inout Samples a_samples, uint a_flags, float a_roughness)
	{
		if ((a_flags & TruePBRRecord::Subsurface) == 0)
			a_samples.features0 = float4(a_samples.features1.xyz, a_roughness);
		else if ((a_flags & TruePBRRecord::ThinNormals) != 0)
			a_samples.features1.z = a_roughness;
	}

	// White where subsurface and the face normal fill the channels.
	float3 FuzzColor(Samples a_samples, uint a_flags)
	{
		if ((a_flags & TruePBRRecord::Subsurface) == 0)
			return a_samples.features0.xyz;
		return (a_flags & TruePBRRecord::ThinNormals) != 0 ? 1.0 : a_samples.features1.xyz;
	}

	// Subsurface without a thin surface leaves no byte for the map.
	float FuzzRoughness(Samples a_samples, uint a_flags, float a_constant)
	{
		if ((a_flags & TruePBRRecord::FuzzRoughnessTexture) == 0 || (a_flags & (TruePBRRecord::Subsurface | TruePBRRecord::ThinNormals)) == TruePBRRecord::Subsurface)
			return a_constant;
		return (a_flags & TruePBRRecord::Subsurface) == 0 ? a_samples.features0.w : a_samples.features1.z;
	}

	void Pack(Samples a_samples, inout float4 a_albedo, inout float4 a_environment, inout float4 a_material, inout float4 a_aux)
	{
		const float4 features0 = 1.0 - saturate(a_samples.features0);
		const float4 features1 = 1.0 - saturate(a_samples.features1);
		a_albedo.w = features0.x;
		a_environment.w = features0.y;
		a_aux.w = features0.z;
		a_material.y = features0.w;
		a_material.z = features1.x;
		a_aux.y = features1.y;
		a_environment.y = features1.z;
		a_environment.z = features1.w;
	}

	// Lobes fill the byte of the ground mark; blue hides one step best.
	void StoreGroundContact(inout float4 a_aux, bool a_contact)
	{
		a_aux.w = ((uint(round(a_aux.w * 255.0)) & ~1u) | uint(a_contact)) / 255.0;
	}

	bool ReadGroundContact(float4 a_aux)
	{
		return (uint(round(a_aux.w * 255.0)) & 1) != 0;
	}

	// Decals leave these 3 bytes alone; world space keeps still water steady.
	Samples EncodeFilm(float3 a_normalWS, float a_gloss)
	{
		Samples samples;
		samples.features0 = float4(FO4GBuffer::EncodeViewNormal(-a_normalWS), a_gloss, 1.0);
		samples.features1 = 1.0;
		return samples;
	}

	void DecodeFilm(Samples a_samples, out float3 a_normalWS, out float a_gloss)
	{
		a_normalWS = -FO4GBuffer::DecodeViewNormal(a_samples.features0.xy);
		a_gloss = a_samples.features0.z;
	}

	Samples Unpack(float4 a_albedo, float4 a_environment, float4 a_material, float4 a_aux)
	{
		Samples samples;
		samples.features0 = 1.0 - float4(a_albedo.w, a_environment.w, a_aux.w, a_material.y);
		samples.features1 = 1.0 - float4(a_material.z, a_aux.y, a_environment.yz);
		return samples;
	}
}
#endif
