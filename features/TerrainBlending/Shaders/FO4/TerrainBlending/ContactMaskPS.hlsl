// SPDX-License-Identifier: GPL-3.0-only
#include "FO4/GBufferViews.hlsli"
#include "FO4/TerrainBlending/Contact.hlsli"
#include "FO4/TruePBR/FeatureBytes.hlsli"

cbuffer ContactQuads : register(b0)
{
	float4 QuadOrigin[ContactLayout::MaxQuads];
	uint QuadCount;
};

struct Output
{
	uint surface: SV_Target0;
	// The replays test it for equality.
	float code: SV_Depth;
};

Output main(float4 screenPosition : SV_Position)
{
	Output output = (Output)0;
	const int2 pixel = screenPosition.xy;
	const float4 aux = FO4GBufferViews::Aux.Load(int3(pixel, 0));
	const uint record = TruePBRRecord::UnpackId(FO4GBufferViews::F0.Load(int3(pixel, 0)).w);
	const bool lobes = TruePBRRecord::HoldsLobes(record);
	[branch] if (lobes ? !TruePBRFeatureBytes::ReadGroundContact(aux) : !GroundContact::IsMarked(aux.y))
	{
		discard;
		return output;
	}
	const float3 position = FO4Contact::Position(pixel);
	uint quad = 0;
	[loop] while (quad < QuadCount && (any(position.xy < QuadOrigin[quad].xy) || any(position.xy >= QuadOrigin[quad].xy + ContactLayout::QuadSize)))++ quad;
	[branch] if (quad == QuadCount)
	{
		discard;
		return output;
	}
	const FO4Contact::Surface surface = FO4Contact::Evaluate(pixel, lobes ? -1.0 : GroundContact::DecodeMark(aux.y), position, QuadOrigin[quad].xyz, quad * ContactLayout::QuadBytes);
	// Lobes and films fill the lean's byte.
	const float blend = FO4Contact::Blend(pixel, surface, record != 0 ? surface.flatNormal.xy : GroundContact::DecodeLean(aux.w));
	output.surface = FO4Contact::PackSurface(surface.tilt, blend, float2(FO4Contact::Odds(pixel.yx), FO4Contact::Odds(pixel)));
	if (FO4Contact::UnpackBlend(output.surface) == 0.0)
		discard;
	output.code = ContactLayout::MaskDepth(quad);
	return output;
}
