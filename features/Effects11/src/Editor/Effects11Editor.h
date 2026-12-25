#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "OverlayPanel.h"

struct Setting;
class Effect;

namespace Overlays
{
	struct RowInfo;
}

namespace UITree
{
	struct ViewOptions;
}

/**
 * @brief Standalone ENB-style editor for Effects 11 presets.
 *
 * Draws two panels at the screen edges so the scene stays visible while tuning:
 * "Effects 11" for enbseries.ini and weather file settings, and "Shader Parameters"
 * for the preset's .fx files. It is opened from the Effects 11 feature page or the
 * editor hotkey. The Community Shaders menu and the editor are never shown together.
 */
// FO4: DearModdingUI has no client windows. The editor is the content of one DearModdingUI overlay page that the host
// registers, shows while IsOpen() and gives overlay focus; the host shell and a focused overlay are never shown together.
class Effects11Editor
{
public:
	static Effects11Editor& GetSingleton();

	// FO4: a DearModdingUI client cannot close or reopen the host's menu, so there is no return to the menu.
	/** @brief Opens the editor. */
	void Open();

	/** @brief Closes the editor. The host calls this when the editor's page loses overlay focus (Esc). */
	void Close();

	/** @brief Hotkey entry point: opens the editor, or closes it. */
	void Toggle();

	bool IsOpen() const { return open.load(std::memory_order_relaxed); }

	/** @brief Draws the editor panels. Called once per frame by the editor's DearModdingUI overlay page while open. */
	void Draw();

	/** @brief Draws the status summary and "Open editor" launcher on the Effects 11 feature page. */
	void DrawLauncher();

private:
	Effects11Editor() = default;

	/** Time-of-day focus: which period values are shown. 0-7 select a single TimeOfDayValue index. */
	static constexpr int kFocusCurrent = -2;
	static constexpr int kFocusAll = -1;

	enum class PendingAction
	{
		None,
		Revert,
		ReloadShaders
	};

	// Windows
	void DrawSettingsWindow();
	void DrawShaderWindow();
	void DrawNoPreset();
	void DrawOverlayWindow();

	// Settings window parts
	void DrawToolbar();
	void DrawStatus();
	void DrawSearchBar(std::string& a_filter, const char* a_hint);
	void DrawPeriodFocusCombo();
	void DrawSections();
	std::vector<const Setting*> CollectRows(const std::string& a_category, const char* a_name) const;
	void DrawCategory(const std::string& a_category, const char* a_name, const char* a_description, const std::vector<const Setting*>& a_rows);
	void DrawCategoryWeatherToggle(const std::string& a_category);
	void DrawWeatherFileList();
	void DrawSettingRow(const Setting& a_setting, bool a_categoryActive);
	void DrawTimeOfDayRows(const Setting& a_setting, const char* a_label, bool a_editable, bool& a_labelHovered);
	void DrawColorTimeOfDayRow(const Setting& a_setting, const char* a_label, bool a_editable, bool& a_labelHovered);
	void DrawSettingTooltip(const Setting& a_setting, const std::string& a_name, bool a_dependencyMet, const Overlays::RowInfo* a_overlayRow);

	// Shader window parts
	void DrawEffectSection(Effect& a_effect, uint32_t a_enableSettingID, const char* a_friendlyName, UITree::ViewOptions& a_totals);
	int CountHiddenPeriodParameters() const;

	// Actions
	/** @brief Re-resolves the active preset's paths and which part of its layout is missing. */
	void RefreshPresetPaths();
	/** @brief Saves the preset and its overlays. @return False when nothing was loaded or an overlay write failed; unsaved changes stay marked. */
	bool Save();
	/** @return False when the preset could not be read again. */
	bool Revert();
	void ReloadShaders();
	void RequestAction(PendingAction a_action);
	void DrawPendingActionPopup();
	// FO4: addition, see the definition.
	/** @brief Draws the preset list, which switches presets, with rescan and reload, on the feature page. */
	void DrawPresetSelector();

	// Time of day
	float PeriodWeight(int a_period) const;
	bool IsPeriodActive(int a_period) const;
	bool IsPeriodFocused(int a_period) const;
	bool IsEffectPeriodShown(const std::string& a_period) const;
	std::vector<int> FocusedPeriods(bool a_exteriorOnly) const;
	std::string ActivePeriodSummary(bool a_withWeights) const;
	bool IsInterior() const;

	/** @brief File that edits to this category's weather-aware settings are written to. */
	std::string EditTargetFile(const std::string& a_category) const;
	/** @brief Weather whose values SettingManager edits: the one that dominates the current blend. */
	uint32_t EditWeatherID() const;

	std::atomic<bool> open{ false };
	bool showShaderPanel = true;
	bool showOverlayPanel = false;
	OverlayPanel overlayPanel;
	// FO4: content size of the editor's page this frame, which the panels are laid out in.
	dmui::ui::Vec2 pageSize{};
	bool dirty = false;
	bool shaderReloadNeeded = false;
	int periodFocus = kFocusCurrent;
	int hiddenPeriodParameters = 0;
	PendingAction pendingAction = PendingAction::None;
	// FO4: set when an action starts waiting, so its popup is requested once; see DrawPendingActionPopup.
	bool openPendingPopup = false;
	std::string settingsFilter;
	std::string shaderFilter;

	/** Preset file locations, cached because resolving them touches the disk. */
	struct PresetPaths
	{
		/** The first piece of a preset layout that is absent, in lookup order. */
		enum class Missing
		{
			IniFile,
			SeriesFolder,
			MainEffect
		};

		std::string iniFull;
		std::string iniDisplay;
		Missing missing = Missing::MainEffect;
		std::string missingPath;
	} presetPaths;
};
