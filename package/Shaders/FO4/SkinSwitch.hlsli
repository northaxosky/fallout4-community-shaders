#ifndef FO4_SKIN_SWITCH_HLSLI
#define FO4_SKIN_SWITCH_HLSLI

#include "Common/SharedData.hlsli"

namespace FO4Skin
{
	// The host writes zeros while Advanced Skin is off or absent.
	bool Enabled()
	{
		return SharedData::skinData.skinParams.w > 0.0;
	}
}
#endif
