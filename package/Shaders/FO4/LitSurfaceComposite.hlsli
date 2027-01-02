#ifndef FO4_LIT_SURFACE_COMPOSITE_HLSLI
#define FO4_LIT_SURFACE_COMPOSITE_HLSLI

#include "FO4/LitSurface.hlsli"
#ifdef FO4_LIT_REFLECTS
#	include "FO4/EnvironmentReflection.hlsli"
#	include "FO4/ForwardPosition.hlsli"
#	include "FO4/GBuffer.hlsli"
#	include "FO4/GlobalIlluminationConsumer.hlsli"

namespace FO4Lit
{
	// Lighting.hlsl:4012-4017: one reflection serves the smoother surface.
	float3 Reflection(float2 a_pixelPosition, float a_class, SamplerState a_sampler)
	{
		const int3 texel = int3(int2(a_pixelPosition), 0);
		const float3 normalView = FO4GBuffer::DecodeViewNormal(FO4GBufferViews::Normal.Load(texel).xy);
		float gloss = 0.0;
#	ifdef WETNESS_EFFECTS
		const FO4WaterFilm::Film film = FO4StoredFilm::Load(a_pixelPosition, a_class, normalView);
		gloss = film.gloss;
#	endif
		float3 radiance = 0.0;
#	ifdef CS_SKIN
		const bool reflects = gloss > 0.0 || FO4GBufferViews::UsesSkinModel(a_class);
#	else
		const bool reflects = gloss > 0.0;
#	endif
		[branch] if (reflects)
		{
			DynamicCubemaps::Surface surface;
			surface.positionView = FO4Forward::SceneViewPosition(a_pixelPosition);
			surface.normalView = normalView;
			const float3 viewDirection = normalize(-surface.positionView);
			float3 throughput = 1.0;
			float3 weight = 0.0;
#	ifdef CS_SKIN
			const FO4Skin::Surface skin = FO4Skin::Decode(a_pixelPosition, FO4GBufferViews::Material.Load(texel), normalView, viewDirection);
			[branch] if (skin.active)
			{
				FO4Skin::Indirect(skin, viewDirection, throughput, weight);
				gloss = max(gloss, 1.0 - skin.lobes.Roughness);
			}
#	endif
#	ifdef WETNESS_EFFECTS
			FO4WaterFilm::ApplyIndirect(film, viewDirection, throughput, weight);
#	endif
			radiance = weight * FO4Reflection::Radiance(a_pixelPosition, surface, gloss, a_sampler);
		}
		return FO4_VANILLA_INDIRECT(radiance);
	}
}
#endif
#endif
