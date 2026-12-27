#include "Common/ColorManagement.hlsli"
#include "FO4/HairSpecular/Lighting.hlsli"
#include "FO4/ScreenSpaceGI/Contracts.hlsli"
#include "FO4/ShaderFixes.hlsli"
#include "FO4/TruePBR/Record.h"
#include "ScreenSpaceGI/common.hlsli"

Texture2D<float2> Normal : register(t0);
Texture2D<float4> Material : register(t1);
#ifdef GI_SPECULAR
RWTexture2D<float4> NormalGloss : register(u0);
#else
RWTexture2D<float2> NormalGloss : register(u0);
#endif
#ifdef GI
Texture2D<float4> Albedo : register(t2);
Texture2D<float3> Diffuse : register(t3);
Texture2D<float3> DiffuseTiled : register(t4);
Texture2D<float4> Emissive : register(t5);
Texture2D<float3> Specular : register(t6);
Texture2D<float3> SpecularTiled : register(t7);
RWTexture2D<float3> ShadedDiffuse : register(u1);
#endif

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	if (any(pixel >= uint2(FrameDim)))
		return;
	float3 normal = FO4GBuffer::DecodeViewNormal(Normal[pixel]);
	const float4 material = Material[pixel];
	const bool hair = FO4Hair::IsPixel(material.w);
	// FO4: native shadow offsets read MRT1, so hair's facing normal lands here.
	[branch] if (hair)
		normal = FO4Hair::AmbientNormal(FO4Hair::Tangent(material), ScreenToViewPosition((pixel + 0.5) * RcpFrameDim, 1.0));
	// Lighting.hlsl:2473-2474: a thin surface's lit normal can face away.
	else if (TruePBRRecord::IsThinClassTag(material.w) && dot(normal, ScreenToViewPosition((pixel + 0.5) * RcpFrameDim, 1.0)) > 0.0)
		normal = -normal;
	// FO4: spherical native normals become upstream's negated octahedral normal/gloss input.
#ifdef GI_SPECULAR
	NormalGloss[pixel] = float4(GBuffer::EncodeNormal(normal), ShaderFixes::VanillaMaterial(material).x, 0);
#else
	NormalGloss[pixel] = GBuffer::EncodeNormal(normal);
#endif
#ifdef GI
#	ifdef QUARTER_RES
	// FULLRES_LOAD samples only the middle 2x2 texels of each 4x4 block, or the clamped texture edge.
	uint2 phase = pixel & 3;
	if (any(((phase == 0) | (phase == 3)) & (pixel != uint2(TexDim) - 1)))
		return;
#	endif
	float3 diffuse = Diffuse[pixel];
	if (ScreenSpaceGI::Tiled)
		diffuse += DiffuseTiled[pixel];
	// FO4: PBR light holds its base color already.
	// FO4: encode native linear radiance only at the unchanged RadianceToLinear input boundary.
	float3 shaded = 3.0 * (TruePBRRecord::IsClassTag(material.w) ? 1.0 : Albedo[pixel].rgb) * diffuse + Emissive[pixel].rgb;
	// FO4: hair's direct light is in the specular targets.
	[branch] if (hair)
	{
		shaded += Specular[pixel];
		if (ScreenSpaceGI::Tiled)
			shaded += SpecularTiled[pixel];
	}
	ShadedDiffuse[pixel] = ColorManagement::LinearToScene(max(0, shaded));
#endif
}
