#include "Effects11Editor.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <format>
#include <optional>
#include <utility>

#include "EditorWidgets.h"
#include "EffectManager.h"
#include "Effects11.h"
#include "Menu/SettingsEdit.h"
#include "OverlayPanel.h"
#include "Overlays/PresetOverlays.h"
#include "PresetManager.h"
#include "Render/ShaderInjection.h"
#include "SettingManager.h"
#include "SettingsPatches.h"
#include "ShaderPatches.h"
#include "UITree.h"
#include "Utils/FileSystem.h"
#include "Utils/Format.h"
#include "Utils/UI.h"
#include "WeatherManager.h"

namespace
{
	/** @brief Routes shader parameter rows through the overlay manager for marking, locking and edits. */
	void ConfigureOverlayView(UITree::ViewOptions& a_view)
	{
		auto& overlays = Overlays::Manager::GetSingleton();
		a_view.overlayRow = [&overlays](const Effect& a_effect, size_t a_index) { return overlays.GetShaderRow(a_effect, a_index); };
		a_view.takeEdit = [&overlays](Effect& a_effect, size_t a_index, const Overlays::OverlayValue& a_before) { return overlays.TakeShaderEdit(a_effect, a_index, a_before); };
		a_view.allLocked = overlays.AllRowsLocked();
	}

	/** @brief Saves a setting edit to the overlay edit target, or to the base preset when there is none. */
	template <typename T>
	void CommitSettingEdit(const Setting& a_setting, const std::string& a_editFile, const T& a_before, const T& a_after)
	{
		const std::string weatherFile = a_setting.hasWeatherSupport && a_editFile != PresetManager::kEnbSeriesIniName ? a_editFile : std::string();
		if (!Overlays::Manager::GetSingleton().TakeSettingEdit(a_setting.id, weatherFile, SettingValue(a_before), SettingValue(a_after)))
			SettingManager::GetSingleton().SetValue<T>(a_setting.id, a_after);
	}

	/** @brief Whether the overlay edit target forbids editing this setting. */
	bool IsOverlayLocked(uint32_t a_settingID)
	{
		auto& overlays = Overlays::Manager::GetSingleton();
		const auto* row = overlays.GetSettingRow(a_settingID);
		return overlays.AllRowsLocked() || (row && row->locked);
	}

	constexpr uint32_t kInvalidSettingID = 0xFFFFFFFF;
	constexpr float kPanelWidthRatio = 0.26f;
	constexpr float kPanelMinWidth = 340.0f;
	constexpr float kPanelMaxWidth = 620.0f;
	constexpr float kPanelMaxScreenShare = 0.45f;
	constexpr float kActiveWeight = 0.001f;
	constexpr float kInactiveAlpha = 0.45f;
	constexpr float kWeightBarHeight = 3.0f;
	constexpr int kPeriodCount = 8;
	constexpr int kExteriorPeriodCount = 6;

	enum class Group
	{
		General,
		TimeAndWeather,
		Lighting,
		Sky,
		Atmosphere,
		Camera,
		Rain,
		Other,
		Count
	};

	struct CategoryEntry
	{
		std::string_view key;
		Group group;
	};

	// Order within a group is the order sections are listed in
	constexpr CategoryEntry kCategories[] = {
		{ "GLOBAL", Group::General },
		{ "EFFECT", Group::General },
		{ "COLORCORRECTION", Group::General },
		{ "TIMEOFDAY", Group::TimeAndWeather },
		{ "WEATHER", Group::TimeAndWeather },
		{ "ENVIRONMENT", Group::Lighting },
		{ "IMAGEBASEDLIGHTING", Group::Lighting },
		{ "PARTICLE", Group::Lighting },
		{ "LIGHTSPRITE", Group::Lighting },
		{ "FIRE", Group::Lighting },
		{ "WATER", Group::Lighting },
		{ "SKY", Group::Sky },
		{ "SKYSCATTERING", Group::Sky },
		{ "PROCEDURALSUN", Group::Sky },
		{ "SUNGLARE", Group::Sky },
		{ "CLOUDSHADOWS", Group::Sky },
		{ "VOLUMETRICFOG", Group::Atmosphere },
		{ "VOLUMETRICRAYS", Group::Atmosphere },
		{ "RAYS", Group::Atmosphere },
		{ "GAMEVOLUMETRICRAYS", Group::Atmosphere },
		{ "ADAPTATION", Group::Camera },
		{ "DEPTHOFFIELD", Group::Camera },
		{ "BLOOM", Group::Camera },
		{ "LENS", Group::Camera },
		{ "RAIN", Group::Rain },
	};

	bool IsKnownCategory(std::string_view a_category)
	{
		return std::any_of(std::begin(kCategories), std::end(kCategories), [&](const CategoryEntry& e) { return e.key == a_category; });
	}

	const char* GroupName(Group a_group)
	{
		switch (a_group) {
		case Group::General:
			return "General";
		case Group::TimeAndWeather:
			return "Time & Weather";
		case Group::Lighting:
			return "Lighting";
		case Group::Sky:
			return "Sky";
		case Group::Atmosphere:
			return "Atmosphere";
		case Group::Camera:
			return "Camera";
		case Group::Rain:
			return "Rain";
		default:
			return "Other";
		}
	}

	struct CategoryText
	{
		const char* name = nullptr;
		const char* description = nullptr;
	};

	CategoryText GetCategoryText(std::string_view a_category)
	{
		if (a_category == "GLOBAL")
			return { "Global", "Preset-wide switches." };
		if (a_category == "EFFECT")
			return { "Effects", "Turn individual shader files and Effects 11 features on or off." };
		if (a_category == "COLORCORRECTION")
			return { "Color Correction", "Final brightness and gamma, applied after the shader chain." };
		if (a_category == "TIMEOFDAY")
			return { "Time of Day", "When each time-of-day period peaks, in game hours, and how long dawn and dusk last." };
		if (a_category == "WEATHER")
			return { "Weather", "Per-weather values from the files listed in _weatherlist.ini." };
		if (a_category == "ENVIRONMENT")
			return { "Environment", "Sun, ambient and point light strength and color, plus fog." };
		if (a_category == "IMAGEBASEDLIGHTING")
			return { "Image Based Lighting", "Strength of image based lighting." };
		if (a_category == "PARTICLE")
			return { "Particles", "Particle brightness and how much scene lighting affects particles." };
		if (a_category == "LIGHTSPRITE")
			return { "Light Sprites", "Brightness of glow sprites around light sources." };
		if (a_category == "FIRE")
			return { "Fire", "Brightness and contrast of fire." };
		if (a_category == "WATER")
			return { "Water", "Water color, waves, fresnel, sun response and reflections." };
		if (a_category == "SKY")
			return { "Sky", "Sky gradient, clouds, sun, moon and stars." };
		if (a_category == "SKYSCATTERING")
			return { "Sky Scattering", "Atmospheric scattering for the sky and cloud lighting." };
		if (a_category == "PROCEDURALSUN")
			return { "Procedural Sun", "Size, edge and glow of the procedural sun disk." };
		if (a_category == "SUNGLARE")
			return { "Sun Glare", "Glow around the sun." };
		if (a_category == "CLOUDSHADOWS")
			return { "Cloud Shadows", "Strength of the shadows clouds cast on the ground." };
		if (a_category == "VOLUMETRICFOG")
			return { "Volumetric Fog", "Brightness, color, opacity and shadowing of fog volume effects." };
		if (a_category == "VOLUMETRICRAYS")
			return { "Volumetric Rays", "Effects 11 sun rays." };
		if (a_category == "RAYS")
			return { "Sun Rays", "Screen-space light shafts streaming from the sun, or from a moon at night." };
		if (a_category == "GAMEVOLUMETRICRAYS")
			return { "Game Volumetric Rays", "Adjustments to the game's own god rays." };
		if (a_category == "ADAPTATION")
			return { "Adaptation", "Eye adaptation: how fast and how far exposure follows scene brightness." };
		if (a_category == "DEPTHOFFIELD")
			return { "Depth of Field", "How fast focus and aperture follow the scene." };
		if (a_category == "BLOOM")
			return { "Bloom", "Overall bloom amount handed to the shaders." };
		if (a_category == "LENS")
			return { "Lens", "Overall lens effect amount handed to the shaders." };
		if (a_category == "RAIN")
			return { "Rain", "Motion stretch and transparency of rain drops." };
		return {};
	}

	const char* PeriodName(int a_period)
	{
		switch (a_period) {
		case 0:
			return "Dawn";
		case 1:
			return "Sunrise";
		case 2:
			return "Day";
		case 3:
			return "Sunset";
		case 4:
			return "Dusk";
		case 5:
			return "Night";
		case 6:
			return "Interior Day";
		case 7:
			return "Interior Night";
		default:
			return "";
		}
	}

	/** Title-cases an unknown ini section ("NEWSECTION" -> "Newsection") so it reads like the others. */
	std::string FallbackCategoryName(const std::string& a_category)
	{
		std::string name = a_category;
		for (size_t i = 1; i < name.size(); ++i)
			name[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
		return name;
	}

	std::string FormatFloat(float a_value, int a_decimals)
	{
		return std::format("{:.{}f}", a_value, std::clamp(a_decimals, 0, 6));
	}

	std::string FormatColor(const float3& a_color)
	{
		return std::format("{:.3f}, {:.3f}, {:.3f}", a_color.x, a_color.y, a_color.z);
	}

	/** Path of a preset file relative to the game folder, which is how users recognize it. */
	std::string DisplayPath(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		const auto gameFolder = std::filesystem::current_path(ec);
		const auto relative = ec ? std::filesystem::path() : a_path.lexically_relative(gameFolder);
		if (relative.empty() || relative.native().starts_with(std::filesystem::path("..").native()))
			return Util::PathHelpers::ToUtf8(a_path);
		return Util::PathHelpers::ToUtf8(relative);
	}

	/** Shader file whose "Enable..." switch lives in the EFFECT section, if any. */
	Effect* EffectForToggle(const Setting& a_setting)
	{
		if (a_setting.category != "EFFECT")
			return nullptr;
		auto& effectManager = EffectManager::GetSingleton();
		if (a_setting.key == "EnablePrepass")
			return &effectManager.enbEffectPrePass;
		if (a_setting.key == "EnableDepthOfField")
			return &effectManager.enbDepthOfField;
		if (a_setting.key == "EnableBloom")
			return &effectManager.enbBloom;
		if (a_setting.key == "EnableLens")
			return &effectManager.enbLens;
		if (a_setting.key == "EnableAdaptation")
			return &effectManager.enbAdaptation;
		if (a_setting.key == "EnablePostPassShader")
			return &effectManager.enbEffectPostPass;
		return nullptr;
	}

	struct EffectFile
	{
		Effect* effect;
		uint32_t enableSettingID;
		const char* friendlyName;
	};

	/** Shader files in the order the editor lists them; enbeffect.fx is required and has no switch of its own. */
	std::vector<EffectFile> GetEffectFiles()
	{
		auto& effectManager = EffectManager::GetSingleton();
		const auto& ids = effectManager.ids;
		return {
			{ &effectManager.enbEffect, kInvalidSettingID, "Main Effect" },
			{ &effectManager.enbEffectPrePass, ids.usePrePass, "Pre Pass" },
			{ &effectManager.enbDepthOfField, ids.useDepthOfField, "Depth of Field" },
			{ &effectManager.enbBloom, ids.useBloom, "Bloom" },
			{ &effectManager.enbLens, ids.useLens, "Lens" },
			{ &effectManager.enbAdaptation, ids.useAdaptation, "Adaptation" },
			{ &effectManager.enbEffectPostPass, ids.usePostPass, "Post Pass" },
		};
	}

	/** True when a parameter of the effect matches the search, so empty sections can be skipped. */
	bool EffectHasMatches(const Effect& a_effect, std::string_view a_filter)
	{
		if (a_filter.empty())
			return true;
		if (a_effect.uiTechniques.size() > 1 && Effects11UI::ContainsNoCase(a_effect.techniqueDropdown.name, a_filter))
			return true;
		for (const auto& uiVar : a_effect.uiVariables) {
			if (uiVar.isLabel || uiVar.isHidden || uiVar.displayName.empty())
				continue;
			if (Effects11UI::ContainsNoCase(uiVar.displayName, a_filter) || Effects11UI::ContainsNoCase(uiVar.name, a_filter) ||
				Effects11UI::ContainsNoCase(uiVar.group, a_filter))
				return true;
		}
		return false;
	}

	constexpr float kOverlayPanelHeightShare = 0.5f;
	// FO4: width of the colour popup that stands for the picker, in font sizes.
	constexpr float kColorPopupWidthEm = 18.0f;

	// FO4: the panels share the editor's DearModdingUI page, so the page's content width stands for the viewport's.
	/** @brief Width shared by the editor panels, scaled to the page and UI scale. */
	float PanelWidth(float a_pageWidth)
	{
		const float scale = Util::GetUIScale();
		const float maxWidth = (std::max)(kPanelMinWidth * scale, (std::min)(kPanelMaxWidth * scale, a_pageWidth * kPanelMaxScreenShare));
		return std::clamp(a_pageWidth * kPanelWidthRatio, kPanelMinWidth * scale, maxWidth);
	}

	// FO4: DearModdingUI has no SetNextWindowPos or SetNextWindowSize; a panel is placed by the cursor on the page's
	// one line and sized when it begins, so the placement functions return the size.
	/** @brief Places the overlay panel beside the left settings panel, half the page tall. */
	dmui::ui::Vec2 SetNextOverlayPanelPlacement(const dmui::ui::Vec2& a_page)
	{
		dmui::ui::SameLine();
		return { PanelWidth(a_page.x), a_page.y * kOverlayPanelHeightShare };
	}

	/** Places the next panel along the left or right edge of the page, leaving the middle of the screen free. */
	dmui::ui::Vec2 SetNextPanelPlacement(const dmui::ui::Vec2& a_page, bool a_rightSide)
	{
		const float width = PanelWidth(a_page.x);
		if (a_rightSide) {
			dmui::ui::SameLine();
			if (const float slack = dmui::ui::GetContentRegionAvail().x - width; slack > 0.0f)
				dmui::ui::SetCursorPosX(dmui::ui::GetCursorPosX() + slack);
		}
		return { width, -FLT_MIN };
	}

	// FO4: F4CS has no CS Editor browser widgets; this is their BrowserUI::SameLineIfFits.
	void SameLineIfFits(float width)
	{
		dmui::ui::SameLine();
		if (dmui::ui::GetContentRegionAvail().x < width)
			dmui::ui::NewLine();
	}

	// FO4: there is no Scene Layer header. Put the switch above the settings it controls.
	void DrawSceneControl(std::string_view category)
	{
		auto& presets = PresetManager::GetSingleton();
		const auto* effects = Effects11::GetSingleton();
		if (!presets.IsUnifiedPackActive() || !effects->IsLoaded() || !effects->enableEffect)
			return;

		for (size_t i = 0; i < static_cast<size_t>(E11Handoff::Feature::Count); ++i) {
			const auto feature = static_cast<E11Handoff::Feature>(i);
			if (!Util::IEquals(category, E11Handoff::GetShortName(feature)))
				continue;

			bool handedOff = effects->IsHandedOff(feature);
			if (dmui::ui::Checkbox("Control with Community Shaders", &handedOff))
				presets.SetSceneControl(feature, handedOff);
			Util::AddTooltip("Use the Community Shaders settings for this feature. Your choice is saved immediately for this pack.");
			if (presets.GetOverrides().GetSceneControl(feature).has_value()) {
				constexpr auto reset = "Use pack default";
				SameLineIfFits(dmui::ui::CalcTextSize(reset).x + dmui::ui::GetFrameHeight());
				if (Util::Button(reset))
					presets.SetSceneControl(feature, std::nullopt);
			}
			if (presets.HasSceneControlError(feature))
				Util::Text::WrappedError("%s", "Could not save this choice. Check the pack's user overrides and reload the preset before trying again.");
			return;
		}
	}

	// FO4: DearModdingUI has no MenuItem; a Selectable in the popup is the menu entry, disabled by its flag.
	bool MenuItemResetFloat(float& a_value, float a_default, int a_decimals)
	{
		const std::string label = std::format("{} ({})", "Reset to default", FormatFloat(a_default, a_decimals));
		if (!dmui::ui::Selectable(label.c_str()))
			return false;
		a_value = a_default;
		return true;
	}

	bool MenuItemsFloatClipboard(float& a_value, float a_min, float a_max, int a_decimals)
	{
		if (dmui::ui::Selectable("Copy"))
			Effects11UI::Clipboard::SetFloat(a_value);
		const bool canPaste = Effects11UI::Clipboard::HasFloat();
		const std::string paste = canPaste ? std::format("{} ({})", "Paste", FormatFloat(Effects11UI::Clipboard::GetFloat(), a_decimals)) : "Paste";
		if (!dmui::ui::Selectable(paste.c_str(), false, canPaste ? dmui::ui::SelectableFlags::kNone : dmui::ui::SelectableFlags::kDisabled))
			return false;
		a_value = std::clamp(Effects11UI::Clipboard::GetFloat(), a_min, a_max);
		return true;
	}

	// FO4: DearModdingUI has no GetStyle; the style metrics carry the alpha.
	/** @brief The current style alpha, for dimming values with PushStyleVar. */
	float StyleAlpha()
	{
		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		return metrics.alpha;
	}
}

Effects11Editor& Effects11Editor::GetSingleton()
{
	static Effects11Editor instance;
	return instance;
}

// Open state

// FO4: the DearModdingUI shell belongs to the host and a client can neither close nor reopen it, so opening does not
// close the menu and closing does not return to it; the host gives the editor's page focus once the shell is closed.
void Effects11Editor::Open()
{
	if (!Effects11::GetSingleton()->IsLoaded())
		return;
	RefreshPresetPaths();
	open.store(true, std::memory_order_relaxed);
}

void Effects11Editor::Close()
{
	if (!open.exchange(false, std::memory_order_relaxed))
		return;
	pendingAction = PendingAction::None;
}

void Effects11Editor::Toggle()
{
	if (IsOpen())
		Close();
	else
		Open();
}

// Frame

void Effects11Editor::Draw()
{
	if (!IsOpen())
		return;
	if (!Effects11::GetSingleton()->IsLoaded()) {
		Close();
		return;
	}

	// FO4: DearModdingUI has no client windows and gives focus to one page, so the three windows are panels of the
	// editor's page, drawn left to right: settings, overlays beside it, shader parameters at the right edge.
	pageSize = dmui::ui::GetContentRegionAvail();

	DrawSettingsWindow();
	if (IsOpen() && showOverlayPanel && EffectManager::GetSingleton().IsPresetLoaded())
		DrawOverlayWindow();
	if (IsOpen() && showShaderPanel && EffectManager::GetSingleton().IsPresetLoaded())
		DrawShaderWindow();
}

void Effects11Editor::DrawOverlayWindow()
{
	const OverlayPanel::Callbacks callbacks{
		[this]() { return SetNextOverlayPanelPlacement(pageSize); },
		[this](std::string& a_filter) { DrawSearchBar(a_filter, "Search overlays..."); },
		[this]() { return Revert(); },
	};
	overlayPanel.Draw(showOverlayPanel, dirty, callbacks);
}

// Settings window

void Effects11Editor::DrawSettingsWindow()
{
	const dmui::ui::Vec2 size = SetNextPanelPlacement(pageSize, false);

	bool keepOpen = true;
	// FO4: DearModdingUI has no client windows, so Util::BeginWithRoundedClose becomes a titled panel of the editor's page.
	if (Effects11UI::BeginWindowPanel("Effects11Editor", "Effects 11", &keepOpen, size)) {
		if (!EffectManager::GetSingleton().IsPresetLoaded()) {
			DrawNoPreset();
		} else {
			DrawToolbar();
			dmui::ui::Separator();
			DrawStatus();
			dmui::ui::Separator();
			DrawSearchBar(settingsFilter, "Search settings...");
			DrawPeriodFocusCombo();
			dmui::ui::Spacing();
			// FO4: a scrollable panel without its own background stands for the child window; it is ended only when it began.
			if (dmui::ui::BeginPanel("##sections", { 0.0f, -FLT_MIN }, dmui::ui::PanelFlags::kScrollable | dmui::ui::PanelFlags::kNoBackground)) {
				DrawSections();
				dmui::ui::EndPanel();
			}
		}
		DrawPendingActionPopup();
		Effects11UI::EndWindowPanel();
	}

	if (!keepOpen)
		Close();
}

void Effects11Editor::DrawNoPreset()
{
	const auto& effectManager = EffectManager::GetSingleton();
	const auto& mainEffect = effectManager.enbEffect;

	Util::Text::Warning("%s", "No preset loaded");
	dmui::ui::Spacing();
	dmui::ui::PushTextWrapPos(0.0f);
	if (const auto failure = effectManager.GetFailure(); !failure.empty() && mainEffect.GetErrors().empty()) {
		// FO4: no shader error, so the preset stopped while it was read or drawn.
		dmui::ui::TextUnformatted("The preset stopped with an error, so Effects 11 stays off until it is reloaded.");
		Util::Text::WrappedError("%s", failure.c_str());
	} else if (mainEffect.IsFilePresent()) {
		dmui::ui::TextUnformatted("enbeffect.fx was found but failed to compile, so Effects 11 stays off until it is fixed.");
		for (const auto& error : mainEffect.GetErrors())
			Util::Text::WrappedError("%s", error.c_str());
	} else {
		switch (presetPaths.missing) {
		case PresetPaths::Missing::IniFile:
			dmui::ui::TextUnformatted(
				"enbseries.ini was not found. Install an ENB-style preset with enbseries.ini in the game folder "
				"or in Data, then click Reload Shaders.");
			break;
		case PresetPaths::Missing::SeriesFolder:
			dmui::ui::TextUnformatted(
				"enbseries.ini was found, but the enbseries folder is missing. Install the preset's enbseries "
				"folder in the game folder or in Data, then click Reload Shaders.");
			break;
		case PresetPaths::Missing::MainEffect:
			dmui::ui::TextUnformatted(
				"Effects 11 couldn't find enbeffect.fx in the enbseries folder or beside enbseries.ini. "
				"If the preset comes with a separate shader mod, install and enable it, then click Reload Shaders.");
			break;
		}
	}
	dmui::ui::PopTextWrapPos();

	dmui::ui::Spacing();
	if (!mainEffect.IsFilePresent()) {
		dmui::ui::PushTextWrapPos(0.0f);
		Util::TextUnformattedDisabled("Looking for:");
		dmui::ui::TextUnformatted(presetPaths.missingPath.c_str());
		dmui::ui::PopTextWrapPos();
		dmui::ui::Spacing();
	}

	if (dirty && effectManager.HasPresetValues()) {
		if (Util::Button("Save"))
			Save();
		Util::AddTooltip("There are unsaved changes. Click to save.");
		dmui::ui::SameLine();
	}
	if (Util::Button("Reload Shaders"))
		RequestAction(PendingAction::ReloadShaders);
}

void Effects11Editor::DrawToolbar()
{
	auto& settingManager = SettingManager::GetSingleton();

	const uint32_t useEffectID = settingManager.GetSettingID("UseEffect", "GLOBAL");
	bool enabled = settingManager.GetValue<bool>(useEffectID);
	{
		const Util::DisableGuard disable(IsOverlayLocked(useEffectID));
		if (dmui::ui::Checkbox("Enable Effects 11", &enabled)) {
			const auto& setting = *settingManager.GetSettingInfo(useEffectID);
			CommitSettingEdit(setting, EditTargetFile(setting.category), !enabled, enabled);
			dirty = true;
		}
	}
	// FO4: hotkeys are DearModdingUI host actions bound in the host's own interface, so the tooltip names no key.
	Util::AddTooltip("Master switch for the whole preset.");
	// FO4: the hotkey leaves the preset's switch alone, so its state is shown beside it.
	if (Effects11::GetSingleton()->IsToggled()) {
		dmui::ui::SameLine();
		Util::Text::Warning("%s", enabled ? "Off by hotkey" : "On by hotkey");
	}

	// Overlay and shader panel toggles, right-aligned on the same line
	const char* overlayLabel = showOverlayPanel ? "Hide Overlays" : "Show Overlays";
	const char* panelLabel = showShaderPanel ? "Hide Shader Parameters" : "Show Shader Parameters";
	DMUI_StyleMetrics style{};
	static_cast<void>(dmui::ui::GetStyleMetrics(style));
	const auto buttonWidth = [&](const char* a_label) { return dmui::ui::CalcTextSize(a_label).x + style.framePadding.x * 2.0f; };
	const float togglesWidth = buttonWidth(overlayLabel) + style.itemSpacing.x + buttonWidth(panelLabel);
	dmui::ui::SameLine();
	const float avail = dmui::ui::GetContentRegionAvail().x;
	if (avail >= togglesWidth)
		dmui::ui::SetCursorPosX(dmui::ui::GetCursorPosX() + avail - togglesWidth);
	else
		dmui::ui::NewLine();
	if (Util::Button(std::format("{}###overlayPanel", overlayLabel).c_str()))
		showOverlayPanel = !showOverlayPanel;
	Util::AddTooltip("Show or hide the Preset Overlays panel: ENB Extender overlays, their Amount and order, and where edits are saved.");
	dmui::ui::SameLine();
	if (Util::Button(std::format("{}###shaderPanel", panelLabel).c_str()))
		showShaderPanel = !showShaderPanel;
	Util::AddTooltip("Show or hide the panel with the .fx shader parameters.");

	// FO4: DearModdingUI has no key query, so there is no Ctrl+S and the tooltip does not name it.
	const char* saveLabel = "Save";
	const char* saveTip = dirty ?
	                          "There are unsaved changes. Click to save." :
	                          "Write every change to enbseries.ini, the weather files and the shader .ini files.";
	if (dirty) {
		auto color = Util::Colors::GetError();
		color.w = 0.75f;
		dmui::ui::PushStyleColor(dmui::ui::Color::kText, color);
	}
	if (Util::Button(saveLabel))
		Save();
	if (dirty)
		dmui::ui::PopStyleColor();
	Util::AddTooltip(saveTip);

	dmui::ui::SameLine();
	if (Util::Button("Revert"))
		RequestAction(PendingAction::Revert);
	Util::AddTooltip("Discard unsaved changes and reload every value from disk.");

	dmui::ui::SameLine();
	// The overlay flag follows the active overlays, so unticking one can clear it again
	const bool reloadNeeded = shaderReloadNeeded || Overlays::Manager::GetSingleton().IsShaderReloadNeeded();
	const char* reloadLabel = "Reload Shaders";
	if (reloadNeeded ? Util::WarningButton(reloadLabel) : Util::Button(reloadLabel))
		RequestAction(PendingAction::ReloadShaders);
	Util::AddTooltip(
		"Recompile the .fx files and reload everything from disk.\n"
		"Use this after changing a compile-time option or editing a shader file.");

	if (reloadNeeded)
		Util::Text::WrappedWarning("%s", "Compile-time options changed. Save, then click Reload Shaders to apply them.");
}

void Effects11Editor::DrawStatus()
{
	auto& settingManager = SettingManager::GetSingleton();
	auto& effectManager = EffectManager::GetSingleton();
	const auto& commonData = effectManager.commonData;

	if (!dmui::ui::BeginTable("##status", 2, dmui::ui::TableFlags::kSizingStretchProp))
		return;
	dmui::ui::TableSetupColumn("##key", dmui::ui::TableColumnFlags::kWidthFixed);
	dmui::ui::TableSetupColumn("##value", dmui::ui::TableColumnFlags::kWidthStretch);

	auto row = [](const char* a_label) {
		dmui::ui::TableNextRow();
		static_cast<void>(dmui::ui::TableSetColumnIndex(0));
		Util::TextUnformattedDisabled(a_label);
		static_cast<void>(dmui::ui::TableSetColumnIndex(1));
	};

	// Preset
	row("Preset");
	{
		dmui::ui::TextUnformatted(presetPaths.iniDisplay.c_str());
		Util::AddTooltip(presetPaths.iniFull.c_str());
		if (const uint32_t failed = effectManager.GetFailedEffectCount()) {
			dmui::ui::SameLine();
			const auto text = std::format("({} failed)", failed);
			Util::Text::Error("%s", text.c_str());
			Util::AddTooltip("See the Shader Parameters panel for the compiler errors.");
		}
	}

	// Time of day
	row("Time");
	{
		const float hour = std::clamp(commonData.weather[3], 0.0f, 24.0f);
		const int totalMinutes = static_cast<int>(hour * 60.0f) % (24 * 60);
		dmui::ui::Text("%02d:%02d   %s", totalMinutes / 60, totalMinutes % 60, ActivePeriodSummary(true).c_str());
		if (dmui::ui::IsItemHovered() && dmui::ui::BeginTooltip()) {
			Util::TextUnformattedDisabled("How much each period contributes right now:");
			for (int period = 0; period < kPeriodCount; ++period) {
				const float weight = PeriodWeight(period);
				if (weight > kActiveWeight)
					dmui::ui::Text("%s  %.0f%%", PeriodName(period), weight * 100.0f);
				else
					Util::TextUnformattedDisabled(std::format("{}  0%", PeriodName(period)).c_str());
			}
			dmui::ui::EndTooltip();
		}
	}

	// Weather
	row("Weather");
	if (!settingManager.IsWeatherSystemEnabled()) {
		Util::TextUnformattedDisabled("Off, enbseries.ini values only");
		Util::AddTooltip("Turn on \"Enable Multiple Weathers\" in the Weather section to use the per-weather files.");
	} else {
		auto& weatherManager = WeatherManager::GetSingleton();
		auto weatherName = [&](uint32_t a_id) -> std::string {
			if (auto* entry = weatherManager.FindWeatherEntry(a_id))
				return entry->fileName;
			return std::format("0x{:08X} (no weather file)", a_id);
		};
		const auto current = effectManager.currentWeatherID;
		const auto previous = effectManager.previousWeatherID;
		const float blend = std::clamp(commonData.weather[2], 0.0f, 1.0f);

		std::string text = weatherName(current);
		if (previous != current && blend < 0.999f)
			text = std::format("{} ({:.0f}%, from {})", text, blend * 100.0f, weatherName(previous));
		dmui::ui::TextUnformatted(text.c_str());
		Util::AddTooltip(
			"The weather file in use. Weathers without a file in _weatherlist.ini use the enbseries.ini values.\n"
			"While weathers blend, edits go to the weather that dominates the blend.");
	}

	// Location
	row("Location");
	dmui::ui::TextUnformatted(IsInterior() ? "Interior" : "Exterior");

	dmui::ui::EndTable();
}

void Effects11Editor::DrawSearchBar(std::string& a_filter, const char* a_hint)
{
	Util::SearchField(a_hint, a_filter, a_hint, dmui::ui::GetContentRegionAvail().x);
	Util::AddTooltip("Filter by name.");
}

void Effects11Editor::DrawPeriodFocusCombo()
{
	// FO4: no AlignTextToFramePadding in DearModdingUI, and lowering the cursor would lower the combo that shares the line.
	Util::TextUnformattedDisabled("Time of day");
	dmui::ui::SameLine();
	dmui::ui::SetNextItemWidth(-FLT_MIN);

	std::string preview;
	if (periodFocus == kFocusCurrent)
		preview = std::format("Current: {}", ActivePeriodSummary(false));
	else if (periodFocus == kFocusAll)
		preview = "All periods";
	else
		preview = PeriodName(periodFocus);

	if (dmui::ui::BeginCombo("##periodFocus", preview.c_str())) {
		if (Util::Selectable("Current time of day", periodFocus == kFocusCurrent))
			periodFocus = kFocusCurrent;
		Util::AddTooltip("Show only the periods that are blended into the image right now.");
		if (Util::Selectable("All periods", periodFocus == kFocusAll))
			periodFocus = kFocusAll;
		dmui::ui::Separator();
		for (int period = 0; period < kPeriodCount; ++period) {
			const float weight = PeriodWeight(period);
			const std::string label = weight > kActiveWeight ? std::format("{}  ({:.0f}%)", PeriodName(period), weight * 100.0f) : PeriodName(period);
			if (Util::Selectable(label.c_str(), periodFocus == period))
				periodFocus = period;
		}
		dmui::ui::EndCombo();
	}
	Util::AddTooltip(
		"Which time-of-day values to show. Values of periods that are not visible right now are dimmed.");

	if (periodFocus >= 0 && !IsPeriodActive(periodFocus)) {
		const auto hint = std::format("{} is not showing right now, so edits to it are not visible yet.", PeriodName(periodFocus));
		dmui::ui::PushTextWrapPos(0.0f);
		Util::TextUnformattedDisabled(hint.c_str());
		dmui::ui::PopTextWrapPos();
	}
}

std::vector<const Setting*> Effects11Editor::CollectRows(const std::string& a_category, const char* a_name) const
{
	auto& settingManager = SettingManager::GetSingleton();
	const bool categoryMatches = Effects11UI::ContainsNoCase(a_name, settingsFilter) || Effects11UI::ContainsNoCase(a_category, settingsFilter);

	std::vector<const Setting*> rows;
	for (const auto& key : settingManager.GetSettingsByCategory(a_category)) {
		// The master switch lives in the toolbar
		if (a_category == "GLOBAL" && key == "UseEffect")
			continue;
		const Setting* setting = settingManager.GetSettingInfo(key, a_category);
		if (!setting)
			continue;
		if (!categoryMatches && !Effects11UI::ContainsNoCase(Effects11UI::PrettifyName(key), settingsFilter) && !Effects11UI::ContainsNoCase(key, settingsFilter))
			continue;
		rows.push_back(setting);
	}
	return rows;
}

void Effects11Editor::DrawSections()
{
	const auto categories = SettingManager::GetSingleton().GetCategories();
	auto registered = [&](std::string_view a_category) {
		return std::find(categories.begin(), categories.end(), a_category) != categories.end();
	};

	bool drewAnything = false;
	for (int groupIndex = 0; groupIndex < static_cast<int>(Group::Count); ++groupIndex) {
		const auto group = static_cast<Group>(groupIndex);

		std::vector<std::string> groupCategories;
		if (group == Group::Other) {
			for (const auto& category : categories)
				if (!IsKnownCategory(category))
					groupCategories.push_back(category);
		} else {
			for (const auto& entry : kCategories)
				if (entry.group == group && registered(entry.key))
					groupCategories.emplace_back(entry.key);
		}

		struct Section
		{
			std::string category;
			std::string name;
			const char* description;
			std::vector<const Setting*> rows;
		};
		std::vector<Section> sections;
		for (const auto& category : groupCategories) {
			const auto text = GetCategoryText(category);
			std::string name = text.name ? text.name : FallbackCategoryName(category);
			auto rows = CollectRows(category, name.c_str());
			if (!rows.empty())
				sections.push_back({ category, std::move(name), text.description, std::move(rows) });
		}
		if (sections.empty())
			continue;

		// FO4: DearModdingUI has no SeparatorText; a separator and a line of text stand for it.
		dmui::ui::Separator();
		dmui::ui::TextUnformatted(GroupName(group));
		for (const auto& section : sections)
			DrawCategory(section.category, section.name.c_str(), section.description, section.rows);
		drewAnything = true;
	}

	if (!drewAnything && !settingsFilter.empty()) {
		const auto text = std::format("No settings match \"{}\".", settingsFilter);
		Util::TextUnformattedDisabled(text.c_str());
	}
}

void Effects11Editor::DrawCategory(const std::string& a_category, const char* a_name, const char* a_description, const std::vector<const Setting*>& a_rows)
{
	auto& settingManager = SettingManager::GetSingleton();
	const bool active = settingManager.IsCategoryEnabled(a_category);
	const bool exteriorOnly = settingManager.IsCategoryExteriorOnly(a_category);
	const bool weatherAware = settingManager.IsWeatherSystemEnabled() && settingManager.CategoryHasWeatherSupport(a_category);

	// FO4: DearModdingUI has no GetItemRectMin or GetItemRectMax; a header spans the content width at frame height,
	// so its rectangle is taken before it is drawn.
	const dmui::ui::Vec2 headerMin = dmui::ui::GetCursorScreenPos();
	const dmui::ui::Vec2 headerMax{ headerMin.x + dmui::ui::GetContentRegionAvail().x, headerMin.y + dmui::ui::GetFrameHeight() };
	const std::string label = std::format("{}###section_{}", a_name, a_category);
	// FO4: DearModdingUI has no SetNextItemOpen, so while searching the section's rows are drawn whatever the header's state.
	const bool expanded = dmui::ui::CollapsingHeader(label.c_str(), a_category == "EFFECT" ? dmui::ui::TreeNodeFlags::kDefaultOpen : dmui::ui::TreeNodeFlags::kNone) ||
	                      !settingsFilter.empty();

	const std::string weatherTag = weatherAware ? EditTargetFile(a_category) : std::string();
	const char* exteriorTag = exteriorOnly && IsInterior() ? "Exterior only" : nullptr;
	const char* offTag = active ? nullptr : "Off";
	const char* sceneTag = E11Handoff::IsE11SettingHandedOff(a_category) ? "Scene" : nullptr;
	Effects11UI::HeaderTags(headerMin, headerMax,
		{ { sceneTag, Util::Colors::GetInfo() },
			{ weatherTag.empty() ? nullptr : weatherTag.c_str(), Util::Colors::GetInfo() },
			{ exteriorTag, Util::Colors::GetWarning() },
			{ offTag, Util::Colors::GetDisabled() } });

	if (dmui::ui::IsItemHovered(dmui::ui::HoveredFlags::kDelayNormal) && dmui::ui::BeginTooltip()) {
		dmui::ui::PushTextWrapPos(dmui::ui::GetFontSize() * Effects11UI::kTooltipWrapEm);
		if (a_description)
			dmui::ui::TextUnformatted(a_description);
		Util::TextUnformattedDisabled(std::format("[{}]", a_category).c_str());
		dmui::ui::PopTextWrapPos();
		dmui::ui::EndTooltip();
	}

	if (!expanded)
		return;

	dmui::ui::PushID(a_category.c_str());
	dmui::ui::PushTextWrapPos(0.0f);
	if (a_description)
		Util::TextUnformattedDisabled(a_description);
	if (exteriorOnly && IsInterior())
		Util::Text::WrappedWarning("%s", "These values only apply outdoors.");
	DrawSceneControl(a_category);
	const bool handedOff = E11Handoff::IsE11SettingHandedOff(a_category);
	if (handedOff)
		Util::Text::WrappedWarning("%s", "Community Shaders controls this feature. The Effects 11 settings below have no effect.");
	dmui::ui::PopTextWrapPos();

	if (!active && !handedOff) {
		const auto [dependencyKey, dependencyCategory] = settingManager.GetCategoryDependency(a_category);
		const uint32_t dependencyID = settingManager.GetSettingID(dependencyKey, dependencyCategory);
		Util::Text::WrappedWarning("%s", "This section is switched off, so its values have no effect.");
		if (dependencyID != kInvalidSettingID) {
			bool on = false;
			const std::string toggle = std::format("{}##dependency", Effects11UI::PrettifyName(dependencyKey));
			const Util::DisableGuard disable(IsOverlayLocked(dependencyID));
			if (dmui::ui::Checkbox(toggle.c_str(), &on)) {
				const auto& setting = *settingManager.GetSettingInfo(dependencyID);
				CommitSettingEdit(setting, EditTargetFile(setting.category), false, true);
				dirty = true;
			}
		}
	}

	// FO4: in Skyrim rain is drawn by Real Rain; F4CS has no such feature, so this section is never usable.
	const bool usable = a_category != "RAIN";
	if (!usable)
		Util::Text::WrappedWarning("%s", "Rain is unavailable: Fallout 4 Community Shaders has no Real Rain feature");

	if (weatherAware && !handedOff)
		DrawCategoryWeatherToggle(a_category);

	if (Effects11UI::BeginPropertyTable("##rows")) {
		for (const auto* setting : a_rows)
			DrawSettingRow(*setting, active && usable && !handedOff);
		Effects11UI::EndPropertyTable();
	}

	if (a_category == "WEATHER")
		DrawWeatherFileList();

	dmui::ui::PopID();
	dmui::ui::Spacing();
}

void Effects11Editor::DrawCategoryWeatherToggle(const std::string& a_category)
{
	auto& settingManager = SettingManager::GetSingleton();
	const bool interior = IsInterior();
	if (interior && settingManager.IsCategoryExteriorOnly(a_category))
		return;

	bool perWeather = !(interior ? settingManager.GetIgnoreWeatherSystemInterior(a_category) : settingManager.GetIgnoreWeatherSystem(a_category));
	const char* label = interior ? "Per-weather values indoors" : "Per-weather values";
	if (dmui::ui::Checkbox(label, &perWeather)) {
		if (interior)
			settingManager.SetIgnoreWeatherSystemInterior(a_category, !perWeather);
		else
			settingManager.SetIgnoreWeatherSystem(a_category, !perWeather);
		dirty = true;
	}
	const char* interiorTip =
		"On: indoors, this section uses the values of the current weather's file.\n"
		"Off: indoors, it uses the enbseries.ini values (IgnoreWeatherSystemInterior).";
	const char* exteriorTip =
		"On: this section uses the values of the current weather's file.\n"
		"Off: it uses the enbseries.ini values in every weather (IgnoreWeatherSystem).";
	Util::AddTooltip(interior ? interiorTip : exteriorTip);

	const auto target = std::format("Editing {}", EditTargetFile(a_category));
	SameLineIfFits(dmui::ui::CalcTextSize(target.c_str()).x);
	Util::Text::Info("%s", target.c_str());
}

void Effects11Editor::DrawWeatherFileList()
{
	const auto& entries = WeatherManager::GetSingleton().GetWeatherEntries();
	const auto label = std::format("Weather files ({})", entries.size());
	// FO4: DearModdingUI has no TreeNodeEx or TreePop; a collapsing header with indented content is the node.
	if (!dmui::ui::CollapsingHeader(std::format("{}###weatherFiles", label).c_str()))
		return;
	dmui::ui::Indent();

	if (entries.empty()) {
		dmui::ui::PushTextWrapPos(0.0f);
		Util::TextUnformattedDisabled("No weather files are loaded. Weather files are listed in enbseries/_weatherlist.ini.");
		dmui::ui::PopTextWrapPos();
	} else {
		const auto& effectManager = EffectManager::GetSingleton();
		const auto current = effectManager.currentWeatherID;
		const auto previous = effectManager.previousWeatherID;

		std::vector<const WeatherManager::WeatherEntry*> sorted;
		sorted.reserve(entries.size());
		for (const auto& [key, entry] : entries)
			sorted.push_back(&entry);
		std::sort(sorted.begin(), sorted.end(), [](auto* a, auto* b) { return a->fileName < b->fileName; });

		if (dmui::ui::BeginTable("##weatherFiles", 2, dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kRowBg)) {
			for (const auto* entry : sorted) {
				const bool isCurrent = std::find(entry->weatherIDs.begin(), entry->weatherIDs.end(), current) != entry->weatherIDs.end();
				const bool isPrevious = !isCurrent && std::find(entry->weatherIDs.begin(), entry->weatherIDs.end(), previous) != entry->weatherIDs.end();

				dmui::ui::TableNextRow();
				static_cast<void>(dmui::ui::TableSetColumnIndex(0));
				if (isCurrent)
					Util::Text::Info("%s", entry->fileName.c_str());
				else
					dmui::ui::TextUnformatted(entry->fileName.c_str());
				if (isCurrent || isPrevious) {
					dmui::ui::SameLine();
					Util::TextUnformattedDisabled(isCurrent ? "(current)" : "(previous)");
				}

				static_cast<void>(dmui::ui::TableSetColumnIndex(1));
				std::string ids;
				for (size_t i = 0; i < entry->weatherIDs.size(); ++i)
					ids += std::format("{}0x{:06X}", i ? ", " : "", entry->weatherIDs[i]);
				Util::TextUnformattedDisabled(ids.c_str());
			}
			dmui::ui::EndTable();
		}
	}
	dmui::ui::Unindent();
}

void Effects11Editor::DrawSettingRow(const Setting& a_setting, bool a_categoryActive)
{
	auto& settingManager = SettingManager::GetSingleton();
	const std::string name = Effects11UI::PrettifyName(a_setting.key);
	const bool dependencyMet = a_setting.dependsOnKey.empty() || settingManager.GetValue<bool>(a_setting.dependsOnKey, a_setting.dependsOnCategory);
	auto& overlays = Overlays::Manager::GetSingleton();
	const std::string label = overlays.GetSettingRow(a_setting.id) ? name + OverlayPanel::kOverlaidSuffix : name;
	const bool editable = a_categoryActive && dependencyMet && !IsOverlayLocked(a_setting.id) && !E11Handoff::IsE11SettingHandedOff(a_setting.category, a_setting.key);

	dmui::ui::PushID(static_cast<int>(a_setting.id));
	bool labelHovered = false;
	dmui::ui::BeginDisabled(!editable);

	// FO4: DearModdingUI has no IsMouseReleased or BeginPopupContextItem, so each row's context menu is a popup
	// opened by Effects11UI::ContextButton instead of a right-click on the label or value.
	switch (a_setting.type) {
	case SettingType::Bool:
		{
			labelHovered = Effects11UI::PropertyLabel(label.c_str(), !editable);
			Effects11UI::ContextButton("##ctx");
			bool value = settingManager.GetValue<bool>(a_setting.id, true);
			const bool before = value;
			bool changed = dmui::ui::Checkbox("##v", &value);

			if (const auto* effect = EffectForToggle(a_setting); effect && !effect->IsFilePresent()) {
				dmui::ui::SameLine();
				const auto missing = std::format("{} is not in this preset", effect->GetName());
				Util::TextUnformattedDisabled(missing.c_str());
			}

			if (editable) {
				if (dmui::ui::BeginPopup("##ctx")) {
					const bool defaultValue = std::get_if<bool>(&a_setting.defaultValue) && std::get<bool>(a_setting.defaultValue);
					const auto resetLabel = std::format("{} ({})", "Reset to default", defaultValue ? "On" : "Off");
					if (dmui::ui::Selectable(resetLabel.c_str())) {
						value = defaultValue;
						changed = true;
					}
					dmui::ui::EndPopup();
				}
			}

			if (changed) {
				CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
				dirty = true;
			}
			break;
		}
	case SettingType::Float:
		{
			labelHovered = Effects11UI::PropertyLabel(label.c_str(), !editable);
			Effects11UI::ContextButton("##ctx");
			float value = settingManager.GetValue<float>(a_setting.id, true);
			const float before = value;
			const int decimals = Effects11UI::DecimalsForStep(a_setting.step);
			const std::string format = Effects11UI::MakeFormat(decimals);
			bool changed = Effects11UI::FloatValue("##v", &value, a_setting.minValue, a_setting.maxValue, a_setting.step, format.c_str());

			if (editable) {
				if (dmui::ui::BeginPopup("##ctx")) {
					const auto* defaultValue = std::get_if<float>(&a_setting.defaultValue);
					if (defaultValue)
						changed |= MenuItemResetFloat(value, *defaultValue, decimals);
					dmui::ui::Separator();
					changed |= MenuItemsFloatClipboard(value, a_setting.minValue, a_setting.maxValue, decimals);
					dmui::ui::EndPopup();
				}
			}

			if (changed) {
				CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
				dirty = true;
			}
			break;
		}
	case SettingType::TimeOfDay:
		DrawTimeOfDayRows(a_setting, label.c_str(), editable, labelHovered);
		break;
	case SettingType::ColorTimeOfDay:
		DrawColorTimeOfDayRow(a_setting, label.c_str(), editable, labelHovered);
		break;
	}

	dmui::ui::EndDisabled();
	if (labelHovered)
		DrawSettingTooltip(a_setting, name, dependencyMet, overlays.GetSettingRow(a_setting.id));  // re-fetched: a commit above may have rebuilt the rows
	dmui::ui::PopID();
}

void Effects11Editor::DrawTimeOfDayRows(const Setting& a_setting, const char* a_label, bool a_editable, bool& a_labelHovered)
{
	auto& settingManager = SettingManager::GetSingleton();
	auto value = settingManager.GetValue<TimeOfDayValue>(a_setting.id, true);
	const auto before = value;
	const auto* defaults = std::get_if<TimeOfDayValue>(&a_setting.defaultValue);
	const bool exteriorOnly = settingManager.IsCategoryExteriorOnly(a_setting.category);
	const int applicable = exteriorOnly ? kExteriorPeriodCount : kPeriodCount;
	const int decimals = Effects11UI::DecimalsForStep(a_setting.step);
	const auto periods = FocusedPeriods(exteriorOnly);

	if (periods.empty()) {
		a_labelHovered = Effects11UI::PropertyLabel(a_label, true);
		Effects11UI::AlignTextToFramePadding();
		Util::TextUnformattedDisabled("Not used in this period");
		return;
	}

	bool changed = false;
	for (size_t i = 0; i < periods.size(); ++i) {
		const int period = periods[i];
		if (i == 0)
			a_labelHovered = Effects11UI::PropertyLabel(a_label, !a_editable);
		else
			Effects11UI::PropertyContinuation();

		const bool inactive = !IsPeriodActive(period);
		if (inactive)
			dmui::ui::PushStyleVar(dmui::ui::StyleVar::kAlpha, StyleAlpha() * kInactiveAlpha);
		dmui::ui::PushID(period);
		Effects11UI::ContextButton("##ctx");

		const std::string format = Effects11UI::MakeFormat(decimals, PeriodName(period));
		changed |= Effects11UI::FloatValue("##v", &value.values[period], a_setting.minValue, a_setting.maxValue, a_setting.step, format.c_str());

		if (a_editable) {
			if (dmui::ui::BeginPopup("##ctx")) {
				float periodValue = value.values[period];
				Util::TextUnformattedDisabled(PeriodName(period));
				if (defaults && MenuItemResetFloat(periodValue, defaults->values[period], decimals))
					changed = true;
				if (defaults && dmui::ui::Selectable("Reset all periods to default")) {
					std::copy_n(defaults->values, kPeriodCount, value.values);
					periodValue = value.values[period];
					changed = true;
				}
				const auto setAll = std::format("Set all periods to {}", FormatFloat(periodValue, decimals));
				if (dmui::ui::Selectable(setAll.c_str())) {
					std::fill_n(value.values, applicable, periodValue);
					changed = true;
				}
				dmui::ui::Separator();
				if (MenuItemsFloatClipboard(periodValue, a_setting.minValue, a_setting.maxValue, decimals))
					changed = true;
				value.values[period] = periodValue;
				dmui::ui::EndPopup();
			}
		}

		dmui::ui::PopID();
		if (inactive)
			dmui::ui::PopStyleVar();
	}

	if (changed) {
		CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
		dirty = true;
	}
}

void Effects11Editor::DrawColorTimeOfDayRow(const Setting& a_setting, const char* a_label, bool a_editable, bool& a_labelHovered)
{
	auto& settingManager = SettingManager::GetSingleton();
	auto value = settingManager.GetValue<ColorTimeOfDayValue>(a_setting.id, true);
	const auto before = value;
	const auto* defaults = std::get_if<ColorTimeOfDayValue>(&a_setting.defaultValue);
	const bool exteriorOnly = settingManager.IsCategoryExteriorOnly(a_setting.category);
	const int applicable = exteriorOnly ? kExteriorPeriodCount : kPeriodCount;

	a_labelHovered = Effects11UI::PropertyLabel(a_label, !a_editable);

	DMUI_StyleMetrics style{};
	static_cast<void>(dmui::ui::GetStyleMetrics(style));
	const float swatch = dmui::ui::GetFrameHeight();
	const float spacing = style.itemInnerSpacing.x;
	const float available = dmui::ui::GetContentRegionAvail().x;
	const float barHeight = kWeightBarHeight * Util::GetUIScale();
	float lineWidth = 0.0f;
	bool changed = false;

	for (int period = 0; period < applicable; ++period) {
		if (period > 0 && lineWidth + spacing + swatch <= available) {
			dmui::ui::SameLine(0.0f, spacing);
			lineWidth += spacing + swatch;
		} else {
			lineWidth = swatch;
		}

		const bool focused = IsPeriodFocused(period);
		if (!focused)
			dmui::ui::PushStyleVar(dmui::ui::StyleVar::kAlpha, style.alpha * kInactiveAlpha);
		dmui::ui::PushID(period);

		// FO4: DearModdingUI has no ColorEdit3 or picker and no context menu, so the swatch is a button in the period's
		// colour, and clicking it opens one popup with the colour's channels and the actions of Skyrim's right-click menu.
		const dmui::ui::Vec2 min = dmui::ui::GetCursorScreenPos();
		const dmui::ui::Vec2 max{ min.x + swatch, min.y + swatch };
		const dmui::ui::Vec4 swatchColor{ value.values[period].x, value.values[period].y, value.values[period].z, 1.0f };
		dmui::ui::PushStyleColor(dmui::ui::Color::kButton, swatchColor);
		dmui::ui::PushStyleColor(dmui::ui::Color::kButtonHovered, swatchColor);
		dmui::ui::PushStyleColor(dmui::ui::Color::kButtonActive, swatchColor);
		if (dmui::ui::Button("##c", { swatch, swatch }))
			dmui::ui::OpenPopup("##ctx");
		dmui::ui::PopStyleColor(3);
		const bool swatchHovered = dmui::ui::IsItemHovered(dmui::ui::HoveredFlags::kAllowWhenDisabled);

		// Bar along the bottom of the swatch showing how much this period contributes right now
		const float weight = PeriodWeight(period);
		if (weight > kActiveWeight) {
			dmui::ui::WindowDrawList().AddRectFilled(dmui::ui::Vec2{ min.x, max.y - barHeight }, dmui::ui::Vec2{ min.x + (max.x - min.x) * weight, max.y },
				dmui::ui::GetColorU32(Util::Colors::GetInfo()));
		}

		if (swatchHovered && dmui::ui::BeginTooltip()) {
			if (weight > kActiveWeight)
				dmui::ui::Text("%s  (%.0f%%)", PeriodName(period), weight * 100.0f);
			else
				dmui::ui::TextUnformatted(PeriodName(period));
			Util::TextUnformattedDisabled(FormatColor(value.values[period]).c_str());
			dmui::ui::EndTooltip();
		}

		if (a_editable && dmui::ui::BeginPopup("##ctx")) {
			Util::TextUnformattedDisabled(PeriodName(period));
			dmui::ui::Dummy({ dmui::ui::GetFontSize() * kColorPopupWidthEm, 0.0f });
			float rgb[3] = { value.values[period].x, value.values[period].y, value.values[period].z };
			if (Effects11UI::ColorValue("##rgb", rgb, 3, true)) {
				value.values[period] = { rgb[0], rgb[1], rgb[2] };
				changed = true;
			}
			dmui::ui::Separator();
			if (defaults && dmui::ui::Selectable("Reset to default")) {
				value.values[period] = defaults->values[period];
				changed = true;
			}
			if (defaults && dmui::ui::Selectable("Reset all periods to default")) {
				std::copy_n(defaults->values, kPeriodCount, value.values);
				changed = true;
			}
			if (dmui::ui::Selectable("Use this color for all periods")) {
				std::fill_n(value.values, applicable, value.values[period]);
				changed = true;
			}
			dmui::ui::Separator();
			if (dmui::ui::Selectable("Copy")) {
				const float copy[3] = { value.values[period].x, value.values[period].y, value.values[period].z };
				Effects11UI::Clipboard::SetColor(copy);
			}
			if (dmui::ui::Selectable("Paste", false, Effects11UI::Clipboard::HasColor() ? dmui::ui::SelectableFlags::kNone : dmui::ui::SelectableFlags::kDisabled)) {
				float paste[3];
				Effects11UI::Clipboard::GetColor(paste);
				value.values[period] = { paste[0], paste[1], paste[2] };
				changed = true;
			}
			dmui::ui::EndPopup();
		}

		dmui::ui::PopID();
		if (!focused)
			dmui::ui::PopStyleVar();
	}

	if (changed) {
		CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
		dirty = true;
	}
}

void Effects11Editor::DrawSettingTooltip(const Setting& a_setting, const std::string& a_name, bool a_dependencyMet, const Overlays::RowInfo* a_overlayRow)
{
	if (!dmui::ui::BeginTooltip())
		return;

	auto& settingManager = SettingManager::GetSingleton();
	dmui::ui::PushTextWrapPos(dmui::ui::GetFontSize() * Effects11UI::kTooltipWrapEm);
	dmui::ui::TextUnformatted(a_name.c_str());
	Util::TextUnformattedDisabled(std::format("[{}] {}", a_setting.category, a_setting.key).c_str());

	const int decimals = Effects11UI::DecimalsForStep(a_setting.step);
	switch (a_setting.type) {
	case SettingType::Bool:
		if (const auto* defaultValue = std::get_if<bool>(&a_setting.defaultValue))
			dmui::ui::Text("%s %s", "Default:", *defaultValue ? "On" : "Off");
		break;
	case SettingType::Float:
		dmui::ui::Text("%s %s - %s", "Range:", FormatFloat(a_setting.minValue, decimals).c_str(), FormatFloat(a_setting.maxValue, decimals).c_str());
		if (const auto* defaultValue = std::get_if<float>(&a_setting.defaultValue))
			dmui::ui::Text("%s %s", "Default:", FormatFloat(*defaultValue, decimals).c_str());
		break;
	case SettingType::TimeOfDay:
		dmui::ui::Text("%s %s - %s", "Range:", FormatFloat(a_setting.minValue, decimals).c_str(), FormatFloat(a_setting.maxValue, decimals).c_str());
		if (const auto* defaultValue = std::get_if<TimeOfDayValue>(&a_setting.defaultValue))
			dmui::ui::Text("%s %s", "Default:", FormatFloat(defaultValue->values[0], decimals).c_str());
		dmui::ui::Text("%s %s", "In effect now:", FormatFloat(settingManager.GetInterpolatedTimeOfDayValue(a_setting.key, a_setting.category), decimals).c_str());
		break;
	case SettingType::ColorTimeOfDay:
		dmui::ui::Text("%s %s", "In effect now:", FormatColor(settingManager.GetInterpolatedColorTimeOfDayValue(a_setting.key, a_setting.category)).c_str());
		break;
	}

	const auto& overlayTarget = Overlays::Manager::GetSingleton().GetEditTarget();
	const std::string file = !overlayTarget.empty()      ? overlayTarget :
	                         a_setting.hasWeatherSupport ? EditTargetFile(a_setting.category) :
	                                                       std::string(PresetManager::kEnbSeriesIniName);
	const auto savedTo = std::format("Saved to {}", file);
	Util::Text::Info("%s", savedTo.c_str());

	if (!a_dependencyMet) {
		const auto needs = std::format("Turn on \"{}\" to use this.", Effects11UI::PrettifyName(a_setting.dependsOnKey));
		Util::Text::WrappedWarning("%s", needs.c_str());
	}
	if (a_overlayRow)
		OverlayPanel::DrawRowTooltip(*a_overlayRow);
	// FO4: the context menu opens from the row's button, not a right-click.
	Util::TextUnformattedDisabled("Use a value's ... button for reset, copy and paste.");
	dmui::ui::PopTextWrapPos();
	dmui::ui::EndTooltip();
}

// Shader window

void Effects11Editor::DrawShaderWindow()
{
	const dmui::ui::Vec2 size = SetNextPanelPlacement(pageSize, true);

	bool keepOpen = true;
	if (Effects11UI::BeginWindowPanel("Effects11ShaderParameters", "Shader Parameters", &keepOpen, size)) {
		DrawSearchBar(shaderFilter, "Search parameters...");
		DrawPeriodFocusCombo();

		if (hiddenPeriodParameters > 0 && periodFocus != kFocusAll) {
			const auto hidden = std::format("{} time-of-day parameters are hidden by the Time of day filter.", hiddenPeriodParameters);
			dmui::ui::PushTextWrapPos(0.0f);
			Util::TextUnformattedDisabled(hidden.c_str());
			dmui::ui::PopTextWrapPos();
			// FO4: DearModdingUI has no SmallButton.
			if (dmui::ui::Button("Show all periods"))
				periodFocus = kFocusAll;
		}
		dmui::ui::Spacing();

		if (dmui::ui::BeginPanel("##effects", { 0.0f, -FLT_MIN }, dmui::ui::PanelFlags::kScrollable | dmui::ui::PanelFlags::kNoBackground)) {
			const auto files = GetEffectFiles();
			UITree::ViewOptions totals;

#ifdef ENABLE_ENB_EXTENDER
			// Parameters a preset marks as top level are shared across files and listed first
			std::vector<Effect*> compiled;
			for (const auto& file : files)
				if (file.effect->IsCompiled())
					compiled.push_back(file.effect);
			if (!compiled.empty()) {
				UITree::ViewOptions view;
				ConfigureOverlayView(view);
				view.filter = shaderFilter;
				view.showPeriod = [this](const std::string& a_period) { return IsEffectPeriodShown(a_period); };
				ExtendedEffect::RenderMergedUI(compiled, UITree::FilterMode::TopLevelOnly, &view);
				totals.drawn += view.drawn;
				totals.changed |= view.changed;
				totals.compileTimeChanged |= view.compileTimeChanged;
			}
#endif

			std::string missing;
			for (const auto& file : files) {
				if (!file.effect->IsFilePresent()) {
					missing += (missing.empty() ? "" : ", ") + file.effect->GetName();
					continue;
				}
				DrawEffectSection(*file.effect, file.enableSettingID, file.friendlyName, totals);
			}

			if (!shaderFilter.empty() && totals.drawn == 0) {
				const auto text = std::format("No parameters match \"{}\".", shaderFilter);
				Util::TextUnformattedDisabled(text.c_str());
			}
			if (!missing.empty()) {
				dmui::ui::Spacing();
				const auto text = std::format("Not in this preset: {}", missing);
				dmui::ui::PushTextWrapPos(0.0f);
				Util::TextUnformattedDisabled(text.c_str());
				dmui::ui::PopTextWrapPos();
			}

			if (totals.changed)
				dirty = true;
			// An edit taken by an overlay is tracked by the overlay manager's own flag
			if (totals.compileTimeChanged && Overlays::Manager::GetSingleton().GetEditTarget().empty())
				shaderReloadNeeded = true;
			dmui::ui::EndPanel();
		}
		Effects11UI::EndWindowPanel();
	}

	if (!keepOpen)
		showShaderPanel = false;
	hiddenPeriodParameters = CountHiddenPeriodParameters();
}

void Effects11Editor::DrawEffectSection(Effect& a_effect, uint32_t a_enableSettingID, const char* a_friendlyName, UITree::ViewOptions& a_totals)
{
	auto& settingManager = SettingManager::GetSingleton();
	const std::string fileName = a_effect.GetName();
	const bool failed = !a_effect.GetErrors().empty();
	const bool nameMatches = Effects11UI::ContainsNoCase(a_friendlyName, shaderFilter) || Effects11UI::ContainsNoCase(fileName, shaderFilter);

	// While searching, only list files with a match (errors always stay visible)
	if (!failed && !nameMatches && !EffectHasMatches(a_effect, shaderFilter))
		return;

	dmui::ui::PushID(fileName.c_str());
	DMUI_StyleMetrics style{};
	static_cast<void>(dmui::ui::GetStyleMetrics(style));
	const float rightEdge = dmui::ui::GetCursorPosX() + dmui::ui::GetContentRegionAvail().x;
	const bool hasToggle = a_enableSettingID != kInvalidSettingID;
	const bool enabled = !hasToggle || settingManager.GetValue<bool>(a_enableSettingID);

	// FO4: as in DrawCategory, the header's rectangle is taken before it is drawn and a search draws the section
	// whatever the header's state; the tree flag stands for SetNextItemAllowOverlap.
	const dmui::ui::Vec2 headerMin = dmui::ui::GetCursorScreenPos();
	const dmui::ui::Vec2 headerMax{ headerMin.x + dmui::ui::GetContentRegionAvail().x, headerMin.y + dmui::ui::GetFrameHeight() };
	if (failed)
		dmui::ui::PushStyleColor(dmui::ui::Color::kText, Util::Colors::GetError());
	else if (!enabled)
		dmui::ui::PushStyleColor(dmui::ui::Color::kText, Util::Colors::GetDisabled());
	const bool expanded = dmui::ui::CollapsingHeader(std::format("{}###fx", a_friendlyName).c_str(),
							  dmui::ui::TreeNodeFlags::kAllowOverlap |
								  (&a_effect == &EffectManager::GetSingleton().enbEffect ? dmui::ui::TreeNodeFlags::kDefaultOpen : dmui::ui::TreeNodeFlags::kNone)) ||
	                      !shaderFilter.empty();
	if (failed || !enabled)
		dmui::ui::PopStyleColor();

	const float toggleWidth = hasToggle ? dmui::ui::GetFrameHeight() + style.itemSpacing.x : 0.0f;
	const char* failedTag = failed ? "Failed to compile" : nullptr;
	const char* offTag = !failed && !enabled ? "Off" : nullptr;
	Effects11UI::HeaderTags(headerMin, headerMax,
		{ { fileName.c_str(), Util::Colors::GetDisabled() },
			{ failedTag, Util::Colors::GetError() },
			{ offTag, Util::Colors::GetDisabled() } },
		toggleWidth);

	if (hasToggle) {
		dmui::ui::SameLine();
		dmui::ui::SetCursorPosX(rightEdge - dmui::ui::GetFrameHeight() - style.framePadding.x);
		bool toggle = enabled;
		{
			const Util::DisableGuard disable(IsOverlayLocked(a_enableSettingID));
			if (dmui::ui::Checkbox("##enabled", &toggle)) {
				const auto& setting = *settingManager.GetSettingInfo(a_enableSettingID);
				CommitSettingEdit(setting, EditTargetFile(setting.category), enabled, toggle);
				dirty = true;
			}
		}
		const auto tip = std::format("Run {}. Same switch as in the Effects section.", fileName);
		Util::AddTooltip(tip.c_str());
	}

	if (expanded) {
		if (failed) {
			for (const auto& error : a_effect.GetErrors())
				Util::Text::WrappedError("%s", error.c_str());
			if (dmui::ui::Button("Copy errors")) {
				std::string all;
				for (const auto& error : a_effect.GetErrors())
					all += error + "\n";
				dmui::ui::SetClipboardText(all);
			}
		} else {
#ifdef ENABLE_ENB_EXTENDER
			UITree::ViewOptions view;
			ConfigureOverlayView(view);
			view.filter = nameMatches ? std::string_view{} : std::string_view{ shaderFilter };
			view.showPeriod = [this](const std::string& a_period) { return IsEffectPeriodShown(a_period); };
			Effect* self = &a_effect;
			ExtendedEffect::RenderMergedUI({ &self, 1 }, UITree::FilterMode::NonTopLevelOnly, &view);
			a_totals.drawn += view.drawn;
			a_totals.changed |= view.changed;
			a_totals.compileTimeChanged |= view.compileTimeChanged;
#else
			a_effect.RenderImGui();
			a_totals.drawn++;
#endif
		}
		dmui::ui::Spacing();
	} else if (nameMatches || failed) {
		a_totals.drawn++;
	}
	dmui::ui::PopID();
}

int Effects11Editor::CountHiddenPeriodParameters() const
{
	int hidden = 0;
	for (const auto& file : GetEffectFiles()) {
		if (!file.effect->IsCompiled())
			continue;
		for (const auto& uiVar : file.effect->uiVariables) {
			if (!uiVar.timePeriod.empty() && !uiVar.isHidden && !uiVar.displayName.empty() && !IsEffectPeriodShown(uiVar.timePeriod))
				++hidden;
		}
	}
	return hidden;
}

// Actions

bool Effects11Editor::Save()
{
	if (!EffectManager::GetSingleton().HasPresetValues())
		return false;
	if (!Overlays::Manager::GetSingleton().SavePreset())
		return false;
	dirty = false;
	return true;
}

void Effects11Editor::RefreshPresetPaths()
{
	auto& presetManager = PresetManager::GetSingleton();
	const auto iniPath = presetManager.GetENBSeriesIniPath();
	presetPaths.iniFull = Util::PathHelpers::ToUtf8(iniPath);
	presetPaths.iniDisplay = DisplayPath(iniPath);

	// An incomplete Data layout makes the legacy lookup fall back to the game root, so report against Data
	auto layoutRoot = iniPath.parent_path();
	if (presetManager.IsLegacyActive() && !presetManager.HasLegacyInstall()) {
		const auto dataRoot = std::filesystem::absolute("Data");
		if (std::filesystem::exists(dataRoot / PresetManager::kEnbSeriesIniName) || std::filesystem::exists(dataRoot / PresetManager::kEnbSeriesDirName))
			layoutRoot = dataRoot;
	}

	const auto layoutIniPath = layoutRoot / PresetManager::kEnbSeriesIniName;
	const auto seriesPath = layoutRoot / PresetManager::kEnbSeriesDirName;
	if (!std::filesystem::exists(layoutIniPath)) {
		presetPaths.missing = PresetPaths::Missing::IniFile;
		presetPaths.missingPath = Util::PathHelpers::ToUtf8(layoutIniPath);
	} else if (!std::filesystem::is_directory(seriesPath)) {
		presetPaths.missing = PresetPaths::Missing::SeriesFolder;
		presetPaths.missingPath = Util::PathHelpers::ToUtf8(seriesPath);
	} else {
		presetPaths.missing = PresetPaths::Missing::MainEffect;
		presetPaths.missingPath = Util::PathHelpers::ToUtf8(EffectManager::GetSingleton().enbEffect.GetFilePath());
	}
}

bool Effects11Editor::Revert()
{
	RefreshPresetPaths();
	const bool loaded = EffectManager::GetSingleton().RunLoad([] {
		SettingManager::GetSingleton().Load();
		// Load only overwrites keys present in the ini, so edits to omitted keys must be reset first
		for (const auto& file : GetEffectFiles())
			file.effect->RestoreDefaultValues();
		EffectManager::GetSingleton().Load();
	});
	if (loaded)
		PresetManager::GetSingleton().LoadSceneControl();
	dirty = false;
	shaderReloadNeeded = false;
	return loaded;
}

void Effects11Editor::ReloadShaders()
{
	RefreshPresetPaths();
	Util::ShaderPatches::Load();
	Util::SettingsPatches::Load();
	if (PresetManager::GetSingleton().ReloadActive()) {
		dirty = false;
		shaderReloadNeeded = false;
	}
}

void Effects11Editor::RequestAction(PendingAction a_action)
{
	if (dirty) {
		pendingAction = a_action;
		openPendingPopup = true;
		return;
	}
	if (a_action == PendingAction::Revert)
		Revert();
	else if (a_action == PendingAction::ReloadShaders)
		ReloadShaders();
}

void Effects11Editor::DrawPendingActionPopup()
{
	const char* title = "Unsaved changes###Effects11Unsaved";
	// FO4: DearModdingUI closes a modal on Escape outside this callback, so asking again while the action waits would
	// reopen the dismissed popup; it is asked for once per request.
	if (std::exchange(openPendingPopup, false) && pendingAction != PendingAction::None)
		dmui::ui::OpenPopup(title);

	// FO4: the host places modals and closes one on Escape, so there is no SetNextWindowPos and no Escape test; a
	// modal that is no longer open was dismissed that way, which cancels like the Cancel button.
	bool modalOpen = true;
	if (!dmui::ui::BeginPopupModal(title, modalOpen, false, dmui::ui::WindowFlags::kAlwaysAutoResize)) {
		if (!dmui::ui::IsPopupOpen(title))
			pendingAction = PendingAction::None;
		return;
	}

	const bool reload = pendingAction == PendingAction::ReloadShaders;
	const char* reloadBody = "Reloading shaders reads every value from disk again.\nWhat should happen to your unsaved changes?";
	const char* revertBody = "Reverting discards all unsaved changes.";
	dmui::ui::TextUnformatted(reload ? reloadBody : revertBody);
	dmui::ui::Spacing();

	auto finish = [this]() {
		pendingAction = PendingAction::None;
		dmui::ui::CloseCurrentPopup();
	};

	if (reload) {
		if (Util::SuccessButton("Save and reload")) {
			if (Save())
				ReloadShaders();
			finish();
		}
		dmui::ui::SameLine();
	}
	if (Util::WarningButton(reload ? "Reload without saving" : "Discard changes")) {
		if (reload)
			ReloadShaders();
		else
			Revert();
		finish();
	}
	dmui::ui::SameLine();
	if (Util::Button("Cancel"))
		finish();

	dmui::ui::EndPopup();
}

// Launcher on the feature page

void Effects11Editor::DrawLauncher()
{
	auto& effectManager = EffectManager::GetSingleton();
	auto& settingManager = SettingManager::GetSingleton();
	const bool presetLoaded = effectManager.IsPresetLoaded();

	if (presetLoaded)
		Util::Text::Success("%s", "Preset loaded");
	else
		Util::Text::Warning("%s", "No preset loaded");
	dmui::ui::SameLine();
	if (presetPaths.iniFull.empty())
		RefreshPresetPaths();
	Util::TextUnformattedDisabled(presetPaths.iniDisplay.c_str());
	Util::AddTooltip(presetPaths.iniFull.c_str());

	dmui::ui::Spacing();

	DrawPresetSelector();

	// FO4: F4CS has no post-processing mode selector; the framework's Enabled switch and tonemap arbitration choose
	// the mode, so the editor button stands on its own line. The menu stays open over an opened editor, so the
	// button also closes it.
	if (Util::Button(IsOpen() ? "Close Effects 11 Editor" : "Open Effects 11 Editor"))
		Toggle();
	if (dirty) {
		SameLineIfFits(dmui::ui::CalcTextSize("Save").x);
		auto color = Util::Colors::GetError();
		color.w = 0.75f;
		dmui::ui::PushStyleColor(dmui::ui::Color::kText, color);
		if (Util::Button("Save"))
			Save();
		dmui::ui::PopStyleColor();
		Util::AddTooltip("There are unsaved changes. Click to save.");
	}

	dmui::ui::Spacing();
	dmui::ui::Separator();

	// Without a preset Effects 11 cannot be selected, so the page stays open to explain how to get one.
	const Util::LockedSection modeLock(presetLoaded && !cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kEffects11),
		"Effects 11 is not the active tonemap mode, so its settings have no effect.");
	// FO4: the DearModdingUI host gives the editor focus only while its menu is closed, and Esc ends that focus.
	dmui::ui::PushTextWrapPos(0.0f);
	Util::TextUnformattedDisabled(
		"The editor opens over the game, like the ENB editor, so every change shows live. "
		"Close this menu to use it. Close the editor or press Esc to leave it.");
	dmui::ui::PopTextWrapPos();

	if (!effectManager.enbEffect.IsFilePresent())
		return;

	// FO4: DearModdingUI has no SeparatorText; a separator and a line of text stand for it.
	dmui::ui::Separator();
	dmui::ui::TextUnformatted("Shader files");
	if (!dmui::ui::BeginTable("##files", 2, dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kRowBg))
		return;
	for (const auto& file : GetEffectFiles()) {
		dmui::ui::TableNextRow();
		static_cast<void>(dmui::ui::TableSetColumnIndex(0));
		dmui::ui::TextUnformatted(file.effect->GetName().c_str());
		static_cast<void>(dmui::ui::TableSetColumnIndex(1));
		if (!file.effect->IsFilePresent()) {
			Util::TextUnformattedDisabled("Not in preset");
		} else if (!file.effect->GetErrors().empty()) {
			Util::Text::Error("%s", "Failed to compile");
			if (dmui::ui::IsItemHovered() && dmui::ui::BeginTooltip()) {
				dmui::ui::PushTextWrapPos(dmui::ui::GetFontSize() * 40.0f);
				for (const auto& error : file.effect->GetErrors())
					dmui::ui::TextUnformatted(error.c_str());
				dmui::ui::PopTextWrapPos();
				dmui::ui::EndTooltip();
			}
		} else if (file.enableSettingID != kInvalidSettingID && !settingManager.GetValue<bool>(file.enableSettingID)) {
			Util::TextUnformattedDisabled("Loaded, switched off");
		} else {
			Util::Text::Success("%s", "Loaded");
		}
	}
	dmui::ui::EndTable();
}

// FO4: addition. Skyrim lists and switches Effects 11 presets on its unified Presets page, which F4CS does not have,
// so the feature page carries the selector, with rescan and reload.
void Effects11Editor::DrawPresetSelector()
{
	auto& presetManager = PresetManager::GetSingleton();
	const auto& presets = presetManager.GetPresets();
	const auto& activeId = presetManager.GetActivePresetId();

	std::string preview = activeId;
	for (const auto& preset : presets)
		if (preset.id == activeId)
			preview = preset.displayName;

	std::optional<std::string> selected;
	if (dmui::ui::BeginCombo("Preset", preview.c_str())) {
		for (size_t i = 0; i < presets.size(); ++i) {
			const auto& preset = presets[i];
			dmui::ui::PushID(static_cast<int>(i));
			const std::string label = preset.valid ? preset.displayName : std::format("{} ({})", preset.displayName, preset.invalidReason);
			if (Util::Selectable(label.c_str(), preset.id == activeId, preset.valid ? dmui::ui::SelectableFlags::kNone : dmui::ui::SelectableFlags::kDisabled))
				selected = preset.id;
			dmui::ui::PopID();
		}
		dmui::ui::EndCombo();
	}
	Util::AddTooltip("Choose a standalone preset from Effects11/Presets, an Effects11 pack from Presets or a Legacy installation from the game folder or Data.");

	if (selected) {
		// Choosing the active preset again reads nothing from disk, so its unsaved changes stay
		const bool reloads = *selected != activeId;
		const bool saveFirst = reloads && dirty;
		if ((!saveFirst || Save()) && presetManager.SwitchPreset(*selected, !saveFirst)) {
			// ApplyPreset reads this setting at the next frame and on subsequent launches.
			Effects11::GetSingleton()->StorePreset(*selected);
			if (reloads) {
				dirty = false;
				shaderReloadNeeded = false;
			}
		}
		RefreshPresetPaths();
	}

	if (Util::Button("Rescan")) {
		const auto previousId = activeId;
		if (presetManager.Rescan()) {
			if (activeId != previousId)
				Effects11::GetSingleton()->StorePreset(activeId);
			dirty = false;
			shaderReloadNeeded = false;
		}
		RefreshPresetPaths();
	}
	Util::AddTooltip("Look for presets on disk again.");
	dmui::ui::SameLine();
	{
		const Util::DisableGuard disable(dirty);
		if (Util::Button("Reload")) {
			if (presetManager.ReloadActive())
				shaderReloadNeeded = false;
			RefreshPresetPaths();
		}
	}
	Util::AddTooltip(dirty ? "Save or revert the unsaved changes first." : "Read the active preset from disk again and recompile its shader files.", Util::kTooltipWhenDisabled);

	const auto& effectManager = EffectManager::GetSingleton();
	if (!presetManager.GetSwitchError().empty())
		Util::Text::WrappedError("%s", presetManager.GetSwitchError().c_str());
	else if (const auto failure = effectManager.GetFailure(); !failure.empty())
		Util::Text::WrappedError("%s", failure.c_str());
	dmui::ui::Spacing();
}

// Time of day

float Effects11Editor::PeriodWeight(int a_period) const
{
	const auto& commonData = EffectManager::GetSingleton().commonData;
	if (a_period >= 0 && a_period < 4)
		return commonData.timeOfDay1[a_period];
	if (a_period >= 4 && a_period < kPeriodCount)
		return commonData.timeOfDay2[a_period - 4];
	return 0.0f;
}

bool Effects11Editor::IsPeriodActive(int a_period) const
{
	return PeriodWeight(a_period) > kActiveWeight;
}

bool Effects11Editor::IsPeriodFocused(int a_period) const
{
	if (periodFocus == kFocusAll)
		return true;
	if (periodFocus == kFocusCurrent)
		return IsPeriodActive(a_period);
	return periodFocus == a_period;
}

bool Effects11Editor::IsEffectPeriodShown(const std::string& a_period) const
{
	if (periodFocus == kFocusAll)
		return true;
	// Parameters of shader files use one "Interior" period for both interior periods
	if (a_period == "Interior") {
		return periodFocus == kFocusCurrent ? IsInterior() :
		                                      (periodFocus == 6 || periodFocus == 7);
	}
	static constexpr std::string_view names[] = { "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night" };
	for (int period = 0; period < kExteriorPeriodCount; ++period) {
		if (a_period == names[period])
			return IsPeriodFocused(period);
	}
	return true;
}

std::vector<int> Effects11Editor::FocusedPeriods(bool a_exteriorOnly) const
{
	const int count = a_exteriorOnly ? kExteriorPeriodCount : kPeriodCount;
	std::vector<int> periods;
	if (periodFocus >= 0) {
		if (periodFocus < count)
			periods.push_back(periodFocus);
		return periods;
	}
	if (periodFocus == kFocusCurrent) {
		for (int period = 0; period < count; ++period)
			if (IsPeriodActive(period))
				periods.push_back(period);
		// Exterior-only values while indoors: nothing is active, so show them all rather than nothing
		if (!periods.empty())
			return periods;
	}
	for (int period = 0; period < count; ++period)
		periods.push_back(period);
	return periods;
}

std::string Effects11Editor::ActivePeriodSummary(bool a_withWeights) const
{
	std::vector<std::pair<float, int>> active;
	for (int period = 0; period < kPeriodCount; ++period) {
		const float weight = PeriodWeight(period);
		if (weight > kActiveWeight)
			active.emplace_back(weight, period);
	}
	std::sort(active.begin(), active.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

	std::string summary;
	for (const auto& [weight, period] : active) {
		if (!summary.empty())
			summary += ", ";
		summary += PeriodName(period);
		if (a_withWeights && active.size() > 1)
			summary += std::format(" {:.0f}%", weight * 100.0f);
	}
	return summary.empty() ? "-" : summary;
}

bool Effects11Editor::IsInterior() const
{
	return EffectManager::GetSingleton().commonData.eInteriorFactor > 0.5f;
}

uint32_t Effects11Editor::EditWeatherID() const
{
	return EffectManager::GetSingleton().GetDominantWeatherID();
}

std::string Effects11Editor::EditTargetFile(const std::string& a_category) const
{
	static const std::string baseFile = PresetManager::kEnbSeriesIniName;
	auto& settingManager = SettingManager::GetSingleton();
	if (!settingManager.IsWeatherSystemEnabled() || !settingManager.CategoryHasWeatherSupport(a_category))
		return baseFile;
	const bool ignoreWeather = IsInterior() ? settingManager.GetIgnoreWeatherSystemInterior(a_category) : settingManager.GetIgnoreWeatherSystem(a_category);
	if (ignoreWeather)
		return baseFile;
	if (auto* entry = WeatherManager::GetSingleton().FindWeatherEntry(EditWeatherID()))
		return entry->fileName;
	return baseFile;
}
