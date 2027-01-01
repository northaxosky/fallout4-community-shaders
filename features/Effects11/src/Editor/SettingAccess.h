#pragma once

#include <algorithm>
#include <span>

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

	// Keep these INI and overlay keys for compatibility. FO4 has no matching
	// sky addition, distinct aurora draw or NVGodrays sampling controls.
	inline bool HasRendererControl(const Setting& a_setting)
	{
		const auto& key = a_setting.key;
		if (a_setting.category == "SKY")
			return key != "DisableWrongSkyMath" && key != "AuroraBorealisCurve" && key != "AuroraBorealisIntensity";
		if (a_setting.category == "GAMEVOLUMETRICRAYS")
			return key != "RangeFactor" && key != "DisableGameDithering";
		return true;
	}

	struct Option
	{
		float value;
		const char* label;
	};

	// Keep imported values intact. Offer only the modes the FO4 passes can select.
	inline std::span<const Option> GetOptions(const Setting& a_setting)
	{
		static constexpr Option quality[]{ { -1, "Default" }, { 0, "0" }, { 1, "1" }, { 2, "2" } };
		static constexpr Option scale[]{ { 0, "Default" }, { 0.25f, "25%" }, { 0.5f, "50%" }, { 0.75f, "75%" }, { 1, "100%" } };
		static constexpr Option source[]{ { 0, "Default" }, { 0.25f, "25%" }, { 0.5f, "50%" }, { 1, "100%" } };
		static constexpr Option mixing[]{ { 0, "Separate ambient" }, { 2, "Combined" } };
		const auto& key = a_setting.key;
		const auto& category = a_setting.category;
		if (category == "SSAO_SSIL") {
			if (key == "SamplingQuality" || key == "FilterBluriness")
				return quality;
			if (key == "ResolutionScale")
				return scale;
			if (key == "SourceTexturesScale")
				return source;
			if (key == "AOMixingType" || key == "AOMixingTypeInterior")
				return mixing;
		}
		if ((category == "SHADOW" && key == "DetailedShadowQuality") ||
			(category == "WATER" && key == "DisplacementQuality") ||
			((category == "REFLECTIONS" || category == "COMPLEXPARALLAX") && key == "Quality"))
			return quality;
		return {};
	}

	inline bool SupportsValue(std::span<const Option> a_options, float a_value)
	{
		return a_options.empty() || std::ranges::find(a_options, a_value, &Option::value) != a_options.end();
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
		return { dependencyMet, dependencyMet && HasRendererControl(a_setting) && settings.IsCategoryEnabled(a_setting.category) &&
									!IsOverlayLocked(a_setting.id) && !E11Handoff::IsE11SettingHandedOff(a_setting.category, a_setting.key) };
	}
}
