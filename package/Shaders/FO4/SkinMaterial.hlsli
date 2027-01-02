#ifndef FO4_SKIN_MATERIAL_HLSLI
#define FO4_SKIN_MATERIAL_HLSLI

#include "FO4/PrepassRecordId.h"
#include "FO4/SkinSwitch.hlsli"

namespace FO4Skin
{
	// A row per skin record: its file's values over the common settings.
	StructuredBuffer<SharedData::SkinData> Materials : register(t88);

	SharedData::SkinData Settings(uint a_record)
	{
		SharedData::SkinData settings = SharedData::skinData;
		[branch] if (PrepassRecordId::IsSkin(a_record))
			settings = Materials[a_record - PrepassRecordId::SkinFirst];
		return settings;
	}
}
#endif
