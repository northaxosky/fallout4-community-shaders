#ifndef FO4_TRUE_PBR_RECORD_H
#define FO4_TRUE_PBR_RECORD_H

#ifdef __cplusplus
#	include <array>
#	include <cstddef>
#	include <cstdint>
#else
#	include "FO4/FO4SharedData.hlsli"
#	include "FO4/PrepassRecordId.h"
#endif

// One row per 1-based record id; row 0 is never valid.
namespace TruePBRRecord
{
#ifdef __cplusplus
	using uint = std::uint32_t;
	using float3 = std::array<float, 3>;
	using float4 = std::array<float, 4>;
#endif

	// Upstream's PBR::Flags bits (Common/PBRMath.hlsli).
	static const uint HasEmissive = 1u << 0;
	static const uint Subsurface = 1u << 4;
	static const uint TwoLayer = 1u << 5;
	static const uint ColoredCoat = 1u << 6;
	static const uint InterlayerParallax = 1u << 7;
	static const uint CoatNormal = 1u << 8;
	static const uint Fuzz = 1u << 9;
	static const uint HairMarschner = 1u << 10;
	static const uint Glint = 1u << 11;
	static const uint Foliage = 1u << 13;
	static const uint ThinSurface = 1u << 14;
	// The displacement map's green channel holds the fuzz roughness.
	static const uint FuzzRoughnessTexture = 1u << 15;
	// FO4: the BGSM tree key, which stands in for upstream's TREE_ANIM.
	static const uint Tree = 1u << 30;
	// FO4: the row holds a record; upstream leaves this bit free.
	static const uint Valid = 1u << 31;
	// FO4: the lobes the light passes shade; the others stay off.
	static const uint ShadedLobes = Subsurface | TwoLayer | ColoredCoat | InterlayerParallax | CoatNormal | Fuzz | HairMarschner | Glint | Foliage | ThinSurface | FuzzRoughnessTexture | Tree;
	static const uint ThinSurfaces = Foliage | ThinSurface;
	// Upstream's thinSurfaceNormals (Lighting.hlsl:1365).
	static const uint ThinNormals = ThinSurfaces | Tree;

	// MRT3 alpha of a TruePBR pixel, in 8-bit units.
	static const uint ClassTag = 128;
	// The same, where the stored normal may face away from the viewer.
	static const uint ThinClassTag = 129;
	// A thin surface shaded by upstream's grass rules.
	static const uint GrassClassTag = 130;
	// A blended draw won the pixel; its roughness and F0 hold its water film.
	static const uint BlendedClassTag = 131;
	// F0 target alpha of an opaque pixel: the lobes' record id, 0 for none.
	static const uint IdMask = 0x7FFF;
	static const uint BackFaceBit = 0x8000;
	// The last id: a landscape pixel whose glint layers were blended.
	static const uint LandscapeGlintId = IdMask;
	// A pixel without lobes, whose feature bytes hold its water film.
	static const uint FilmId = IdMask - 1;
	// The same for Marschner hair, which reads nothing else from its record.
	static const uint HairFilmId = IdMask - 2;

	struct Row
	{
		float roughnessScale;
		float specularLevel;
		uint flags;
		float displacementScale;
		float3 subsurfaceColor;
		float subsurfaceOpacity;
		float3 coatColor;
		float coatStrength;
		float coatRoughness;
		float coatSpecularLevel;
		float subsurfaceBalance;
		float fuzzRoughness;  // negative uses the base roughness
		float3 fuzzColor;
		float fuzzWeight;
		float thinSurfaceSpecularWeight;
		float thinSurfaceBackSpecularWeight;
		float thinSurfaceBackRoughnessScale;
		// Scale, 40 - log density, roughness, density randomization.
		float4 glint;
		uint pad;
	};
#ifdef __cplusplus
	static_assert(sizeof(Row) == 112);
	static_assert(offsetof(Row, glint) == 92);
#else
	StructuredBuffer<Row> Records : register(t68);

	// Stock hair blends can leave any of these values while TruePBR is off.
	bool IsClassTag(float a_unorm)
	{
		const float tag = a_unorm * 255.0;
		return FO4SharedData::EnabledTruePBR != 0 && tag > ClassTag - 0.25 && tag < BlendedClassTag + 0.25;
	}

	bool HoldsTag(float a_unorm, uint a_tag)
	{
		return FO4SharedData::EnabledTruePBR != 0 && abs(a_unorm * 255.0 - a_tag) < 0.25;
	}

	bool IsBlendedClassTag(float a_unorm)
	{
		return HoldsTag(a_unorm, BlendedClassTag);
	}

	bool IsGrassClassTag(float a_unorm)
	{
		return HoldsTag(a_unorm, GrassClassTag);
	}

	bool IsThinClassTag(float a_unorm)
	{
		return HoldsTag(a_unorm, ThinClassTag) || IsGrassClassTag(a_unorm);
	}

	// TruePBR.cpp:1747-1774: grass is thin and takes subsurface and fuzz only.
	uint GrassFlags(uint a_flags)
	{
		const uint lobes = (a_flags & (TwoLayer | HairMarschner)) != 0 ? 0 : Subsurface | Fuzz;
		return (a_flags & (Valid | HasEmissive | lobes)) | ThinSurface;
	}

	// Lighting.hlsl:1669: relative index of refraction under the coat.
	float InterlayerEta(float a_coatF0, float a_coatStrength)
	{
		return lerp(1.0, (1.0 - sqrt(a_coatF0)) / (1.0 + sqrt(a_coatF0)), a_coatStrength);
	}

	float PackId(uint a_id, bool a_frontFace)
	{
		return (a_id | (a_frontFace ? 0 : BackFaceBit)) / 65535.0;
	}

	// Of the past ids only grass has lobes; it takes the glint row's back weight.
	float PackLobes(uint a_id, bool a_frontFace)
	{
		return a_id > IdMask ? PackId(LandscapeGlintId, false) : PackId(a_id, a_frontFace);
	}

	uint UnpackId(float a_unorm)
	{
		uint id = PrepassRecordId::Unpack(a_unorm);
#	ifdef CS_SKIN
		// A decal over skin keeps the record of the skin.
		id = PrepassRecordId::IsSkin(id) ? 0 : id;
#	endif
		return id;
	}

	// Films leave the aux ground mark alone; lobes do not.
	bool HoldsLobes(uint a_id)
	{
		return a_id != 0 && a_id != FilmId && a_id != HairFilmId && !PrepassRecordId::IsSkin(a_id);
	}

	bool UnpackBackFace(float a_unorm)
	{
		return (uint(round(a_unorm * 65535.0)) & BackFaceBit) != 0;
	}
#endif
}
#endif
