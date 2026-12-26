#ifndef FO4_PRESET_LIGHTING
#define FO4_PRESET_LIGHTING

#include "FO4/FO4ShaderData.hlsli"

namespace FO4Preset
{
	float3 Desaturate(float3 color, float amount)
	{
		return max(0.0, lerp(color, dot(color, 1.0 / 3.0), amount));
	}

	float3 LocalLight(float3 color)
	{
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_ENVIRONMENT)
		float3 settings = FO4SharedData::PresetLight.xyz;
		// Preserve signed light colours and disabled LLF lights on the identity path.
		[branch] if (any(settings != float3(1, 0, 1)) && any(color != 0.0))
		{
			float3 curved = settings.x == 1.0 ? color : (settings.x > 0.0 ? pow(max(color, 0.0), settings.x) : 1.0);
			return Desaturate(curved, settings.y) * settings.z;
		}
#endif
		return color;
	}
}
#endif
