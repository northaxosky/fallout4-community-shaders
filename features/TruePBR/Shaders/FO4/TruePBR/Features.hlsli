#ifndef FO4_TRUE_PBR_FEATURES_HLSLI
#define FO4_TRUE_PBR_FEATURES_HLSLI

#include "FO4/TruePBR/FeatureBytes.hlsli"
#include "FO4/TruePBR/Glint.hlsli"
#include "FO4/TruePBR/RecordTextures.hlsli"

namespace TruePBRFeatures
{
	// Lighting.hlsl:2543-2598; an unbound map samples as 1.
	TruePBRFeatureBytes::Samples Sample(TruePBRRecord::Row a_row, uint a_bound, float2 a_uv, float4 a_coatSample, float3 a_vertexColor, float3 a_baseColor, float a_baseRoughness)
	{
		TruePBRFeatureBytes::Samples samples;
		samples.features0 = a_coatSample;
		samples.features1 = 1.0;
		[branch] if ((a_bound & PrepassLaneTexture::Features0) != 0)
		{
			[branch] if ((a_row.flags & TruePBRRecord::Subsurface) != 0)
			{
				samples.features0 = SAMPLE_MATERIAL(g_tPbrFeatures0, g_sPbrFeatures0, a_uv);
				samples.features0.xyz *= a_vertexColor;
			}
			samples.features0.xyz = TransferFunctions::LinearToGamma22(samples.features0.xyz);
		}
		else if ((a_row.flags & TruePBRRecord::Subsurface) != 0 && (a_row.flags & TruePBRRecord::ThinSurfaces) != 0)
			samples.features0.xyz = TransferFunctions::LinearToGamma22(a_baseColor);
		[branch] if ((a_bound & PrepassLaneTexture::Features1) != 0)
		{
			samples.features1 = SAMPLE_MATERIAL(g_tPbrFeatures1, g_sPbrFeatures1, a_uv);
			[branch] if ((a_row.flags & TruePBRRecord::TwoLayer) == 0)
				samples.features1.xyz = TransferFunctions::LinearToGamma22(samples.features1.xyz);
		}
		[branch] if ((a_row.flags & TruePBRRecord::Fuzz) != 0)
		{
			// Without the map the constant applies; a byte cannot hold its negative.
			float roughness = a_row.fuzzRoughness < 0.0 ? a_baseRoughness : a_row.fuzzRoughness;
#if !GRASS
			[branch] if ((a_row.flags & TruePBRRecord::FuzzRoughnessTexture) != 0 && (a_bound & PrepassLaneTexture::Displacement) != 0)
				roughness = SAMPLE_MATERIAL(g_tPbrDisplacement, g_sPbrDisplacement, a_uv).g;
#endif
			TruePBRFeatureBytes::StoreFuzz(samples, a_row.flags, roughness);
		}
		return samples;
	}

	// The surface vectors that share the feature channels, in view space.
	struct Geometry
	{
		float2 normal;  // encoded, as lit
		// Rows hold one axis of view space each, flipped on back faces.
		float3x3 frame;
		bool interlayer;
		float3 entryNormal;
		bool thin;
		float3 faceNormal;
		uint2 pixel;
		float2 uv;  // undisplaced
	};

	void AddGeometry(inout TruePBRFeatureBytes::Samples a_samples, TruePBRRecord::Row a_row, uint a_bound, Geometry a_geometry)
	{
// Grass has neither a coat nor glints (TruePBR.cpp:1747-1774).
#if !GRASS
		[branch] if ((a_row.flags & TruePBRRecord::CoatNormal) != 0)
		{
			const float3 coatSample = a_samples.features1.xyz;
			a_samples.features1.xy = a_geometry.normal;
#	if !MODELSPACENORMALS || SKINNED
			[branch] if ((a_bound & PrepassLaneTexture::Features1) != 0)
				a_samples.features1.xy = FO4GBuffer::EncodeViewNormal(normalize(mul(a_geometry.frame, coatSample * 2.0 - 1.0)));
#	endif
		}
		[branch] if (a_geometry.interlayer)
			a_samples.features1.xyz = float3(FO4GBuffer::EncodeViewNormal(a_geometry.entryNormal), 0.0);
		else if ((a_row.flags & TruePBRRecord::TwoLayer) != 0)
			a_samples.features1.z = 1.0;
#endif
		[branch] if (a_geometry.thin)
			a_samples.features1.xy = FO4GBuffer::EncodeViewNormal(a_geometry.faceNormal);
#if !GRASS
		[branch] if ((a_row.flags & TruePBRRecord::Glint) != 0)
			a_samples.features1 = TruePBRGlint::Encode(TruePBRGlint::SelectCell(a_geometry.pixel, a_geometry.uv, a_row.glint), a_geometry.thin, a_samples.features1.xy);
#endif
	}
}
#endif
