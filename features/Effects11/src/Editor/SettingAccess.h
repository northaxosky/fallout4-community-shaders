#pragma once

#include "Overlays/PresetOverlays.h"
#include "SceneHandoff.h"
#include "SettingManager.h"

namespace Effects11UI
{
	inline bool IsOverlayLocked(uint32_t a_settingID)
	{
		auto& overlays = Overlays::Manager::GetSingleton();
		const auto* row = overlays.GetSettingRow(a_settingID);
		return overlays.AllRowsLocked() || (row && row->locked);
	}

	struct SettingAccess
	{
		bool dependencyMet;
		bool editable;
	};

	inline SettingAccess GetSettingAccess(const Setting& a_setting)
	{
		auto& settings = SettingManager::GetSingleton();
		const bool dependencyMet = a_setting.dependsOnKey.empty() || settings.GetValue<bool>(a_setting.dependsOnKey, a_setting.dependsOnCategory);
		return { dependencyMet, dependencyMet && settings.IsCategoryEnabled(a_setting.category) &&
									!IsOverlayLocked(a_setting.id) && !E11Handoff::IsE11SettingHandedOff(a_setting.category, a_setting.key) };
	}
}
