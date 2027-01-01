#include "Effects11Editor.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <optional>
#include <utility>

#include "EditorWidgets.h"
#include "EffectManager.h"
#include "Effects11.h"
#include "Host/HostClient.h"
#include "Menu/SettingWidgets.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "OverlayPanel.h"
#include "Overlays/PresetOverlays.h"
#include "PresetManager.h"
#include "Render/Engine.h"
#include "Render/ShaderInjection.h"
#include "SettingAccess.h"
#include "SettingManager.h"
#include "SettingsPatches.h"
#include "ShaderPatches.h"
#include "UITree.h"
#include "Utils/FileSystem.h"
#include "Utils/Format.h"
#include "WeatherManager.h"

namespace ui = cs::ui;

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

	using Effects11UI::IsOverlayLocked;

	constexpr uint32_t kInvalidSettingID = 0xFFFFFFFF;
	constexpr float kActiveWeight = 0.001f;
	constexpr float kInactiveAlpha = 0.45f;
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
			return { "Color Correction", "Brightness and gamma applied to the HDR scene before the preset shaders." };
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
			return { "Rain", "These settings affect outdoor raindrops when scene processing and the effect shaders are active." };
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
			if (ui::Toggle("scene", handedOff, { .label = "Control with Community Shaders" }))
				presets.SetSceneControl(feature, handedOff);
			ui::TooltipText("Use the Community Shaders settings for this feature. Your choice is saved immediately for this pack.");
			if (presets.GetOverrides().GetSceneControl(feature).has_value()) {
				constexpr auto reset = "Use pack default";
				if (ui::Button({ .label = reset }))
					presets.SetSceneControl(feature, std::nullopt);
			}
			if (presets.HasSceneControlError(feature))
				ui::Text("Could not save this choice. Check the pack's user overrides and reload the preset before trying again.", { .tone = ui::Tone::kError, .wrap = true });
			return;
		}
	}

	// FO4: DearModdingUI has no MenuItem; a Selectable in the popup is the menu entry, disabled by its flag.
	bool MenuItemResetFloat(float& a_value, float a_default, int a_decimals)
	{
		const std::string label = std::format("{} ({})", "Reset to default", FormatFloat(a_default, a_decimals));
		if (!ui::Selectable(label.c_str()))
			return false;
		a_value = a_default;
		return true;
	}

	bool SelectOption(float& a_value, std::span<const Effects11UI::Option> a_options)
	{
		std::vector<ui::ChoiceOption<float>> options;
		for (const auto& option : a_options)
			options.push_back({ option.value, option.label });
		const auto fallback = std::format("{} (uses default)", a_value);
		return ui::Choice("option", a_value, options, { .unmatchedLabel = fallback }).changed;
	}

	bool MenuItemsFloatClipboard(float& a_value, float a_min, float a_max, int a_decimals, std::span<const Effects11UI::Option> a_options = {})
	{
		if (ui::Selectable("Copy"))
			Effects11UI::Clipboard::SetFloat(a_value);
		const bool canPaste = Effects11UI::Clipboard::HasFloat() &&
		                      Effects11UI::SupportsValue(a_options, Effects11UI::Clipboard::GetFloat());
		const std::string paste = canPaste ? std::format("{} ({})", "Paste", FormatFloat(Effects11UI::Clipboard::GetFloat(), a_decimals)) : "Paste";
		if (!ui::Button({ .label = paste, .enabled = canPaste }))
			return false;
		a_value = std::clamp(Effects11UI::Clipboard::GetFloat(), a_min, a_max);
		return true;
	}
}

Effects11Editor& Effects11Editor::GetSingleton()
{
	static Effects11Editor instance;
	return instance;
}

// Both the editor and the cursor must own overlay focus to forward clicks.
const cs::host::FeatureWindow* Effects11::GetWindow()
{
	static const cs::host::FeatureWindow window{
		.pageId = "effects11-editor",
		.title = "Effects 11 Editor",
		.hotkey = { "dearmodding.cs.effects11.editor", "Toggle Effects 11 Editor", dmui::kUnbound, [] { Effects11Editor::GetSingleton().Toggle(); }, dmui::ActionContext::kAlways },
		.shown = [] { return Effects11Editor::GetSingleton().IsOpen(); },
		.options = [] {
			const auto* graphics = cs::engine::GetGraphicsState();
			const float width = graphics ? static_cast<float>(graphics->screenWidth) : 0.f;
			const float height = graphics ? static_cast<float>(graphics->screenHeight) : 0.f;
			return dmui::OverlayOptions{
				.anchor = dmui::Anchor::kScreenPosition,
				.measure = dmui::Measure::kPixels,
				.offset = { 12.f, 12.f },
				.size = { std::max(0.f, width - 24.f), std::max(0.f, height - 24.f) },
				.background = false,
				.border = false,
				.keepGameRunning = true
			}; },
		.draw = [] { Effects11Editor::GetSingleton().Draw(); },
		.canOpen = [] { return Effects11::GetSingleton()->IsLoaded(); },
		.open = [] { Effects11Editor::GetSingleton().Open(); },
		.wantsInput = [] { return Effects11Editor::GetSingleton().IsOpen(); },
		.close = [] { Effects11Editor::GetSingleton().Close(); }
	};
	return &window;
}

std::span<const cs::host::FeatureHotkey> Effects11::GetHotkeys()
{
	static const std::array keys{
		cs::host::FeatureHotkey{ "dearmodding.cs.effects11.toggle", "Toggle Effects 11", dmui::kUnbound, [] {
									if (auto* feature = Effects11::GetSingleton(); feature->IsLoaded())
										feature->ToggleEnabled();
								},
			dmui::ActionContext::kAlways },
		cs::host::FeatureHotkey{ "dearmodding.cs.effects11.cursor", "Show Effects11 Cursor", dmui::kUnbound, [] { Effects11Editor::GetSingleton().OpenCursor(); } }
	};
	return keys;
}

// Open state
void Effects11Editor::Open()
{
	if (!Effects11::GetSingleton()->IsLoaded())
		return;
	RefreshPresetPaths();
	cursorOnly = false;
	open.store(true, std::memory_order_relaxed);
}

void Effects11Editor::OpenCursor()
{
	if (IsOpen() || !cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kEffects11))
		return;
	cs::host::HostClient::Get().OpenWindow(*Effects11::GetSingleton());
	cursorOnly = IsOpen();
}

void Effects11Editor::Close()
{
	if (!open.exchange(false, std::memory_order_relaxed))
		return;
	EffectManager::GetSingleton().SetPointer({});
	cursorOnly = false;
	pendingAction = PendingAction::None;
	openPendingPopup = false;
}

void Effects11Editor::Toggle()
{
	if (IsOpen() && cursorOnly)
		cursorOnly = false;
	else if (IsOpen())
		Close();
	else
		cs::host::HostClient::Get().OpenWindow(*Effects11::GetSingleton());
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

	const bool active = cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kEffects11);
	EffectManager::GetSingleton().SetPointer(active ? ui::Pointer() : DMUI_PointerState{});
	if (cursorOnly) {
		if (!active)
			Close();
		else
			ui::Text("Effects11 cursor. Press Esc to close.");
		return;
	}

	const bool loaded = EffectManager::GetSingleton().IsPresetLoaded();
	const bool overlays = loaded && showOverlayPanel;
	const bool shaders = loaded && showShaderPanel;
	// Keep the middle of the view clear while editing either side.
	const ui::Layout page{ "panels", { ui::Fill(30), ui::Fill(overlays ? 25.f : 1.f),
										 ui::Fill((overlays ? 15.f : 39.f) + (shaders ? 0.f : 29.f)), ui::Fill(shaders ? 30.f : 1.f) } };
	if (!page)
		return;
	page.Next();
	DrawSettingsWindow();
	page.Next();
	if (IsOpen() && overlays && EffectManager::GetSingleton().IsPresetLoaded())
		DrawOverlayWindow();
	page.Next();
	page.Next();
	if (IsOpen() && shaders && EffectManager::GetSingleton().IsPresetLoaded())
		DrawShaderWindow();
}

void Effects11Editor::DrawOverlayWindow()
{
	overlayPanel.Draw(showOverlayPanel, dirty, { [this] { return Revert(); } });
}

void Effects11Editor::DrawSettingsWindow()
{
	bool keepOpen = true;
	if (const ui::Panel body{ "settings", { .scrollable = true } }; body) {
		Effects11UI::WindowTitle("Effects 11", keepOpen);
		if (!EffectManager::GetSingleton().IsPresetLoaded()) {
			DrawNoPreset();
		} else {
			DrawToolbar();
			ui::Separator();
			DrawStatus();
			ui::Separator();
			DrawSearchBar(settingsFilter, "Search settings...");
			DrawPeriodFocusCombo();
			ui::Spacing();
			DrawSections();
		}
		DrawPendingActionPopup();
	}

	if (!keepOpen)
		Close();
}

void Effects11Editor::DrawNoPreset()
{
	const auto& effectManager = EffectManager::GetSingleton();
	const auto& mainEffect = effectManager.enbEffect;

	ui::Text("No preset loaded", { .tone = ui::Tone::kWarning, .wrap = true });
	ui::Spacing();

	if (const auto failure = effectManager.GetFailure(); !failure.empty() && mainEffect.GetErrors().empty()) {
		// FO4: no shader error, so the preset stopped while it was read or drawn.
		ui::Text("The preset stopped with an error, so Effects 11 stays off until it is reloaded.");
		ui::Text(failure.c_str(), { .tone = ui::Tone::kError, .wrap = true });
	} else if (mainEffect.IsFilePresent()) {
		ui::Text("enbeffect.fx was found but failed to compile, so Effects 11 stays off until it is fixed.");
		for (const auto& error : mainEffect.GetErrors())
			ui::Text(error.c_str(), { .tone = ui::Tone::kError, .wrap = true });
	} else {
		switch (presetPaths.missing) {
		case PresetPaths::Missing::IniFile:
			ui::Text(
				"enbseries.ini was not found. Install an ENB-style preset with enbseries.ini in the game folder "
				"or in Data, then click Reload Shaders.");
			break;
		case PresetPaths::Missing::SeriesFolder:
			ui::Text(
				"enbseries.ini was found, but the enbseries folder is missing. Install the preset's enbseries "
				"folder in the game folder or in Data, then click Reload Shaders.");
			break;
		case PresetPaths::Missing::MainEffect:
			ui::Text(
				"Effects 11 couldn't find enbeffect.fx in the enbseries folder or beside enbseries.ini. "
				"If the preset comes with a separate shader mod, install and enable it, then click Reload Shaders.");
			break;
		}
	}

	ui::Spacing();
	if (!mainEffect.IsFilePresent()) {
		ui::Text("Expected file", { .tone = ui::Tone::kMuted, .wrap = true });
		ui::Text(presetPaths.missingPath.c_str());

		ui::Spacing();
	}

	if (dirty && effectManager.HasPresetValues()) {
		if (ui::Button({ .label = "Save" }))
			Save();
		ui::TooltipText("There are unsaved changes. Click to save.");
	}
	if (ui::Button({ .label = "Reload Shaders" }))
		RequestAction(PendingAction::ReloadShaders);
}

void Effects11Editor::DrawToolbar()
{
	auto& settingManager = SettingManager::GetSingleton();

	const uint32_t useEffectID = settingManager.GetSettingID("UseEffect", "GLOBAL");
	bool enabled = settingManager.GetValue<bool>(useEffectID);
	{
		const ui::Disabled disable{ IsOverlayLocked(useEffectID) };
		if (ui::Toggle("enabled", enabled, { .label = "Enable Effects 11" })) {
			const auto& setting = *settingManager.GetSettingInfo(useEffectID);
			CommitSettingEdit(setting, EditTargetFile(setting.category), !enabled, enabled);
			dirty = true;
		}
	}
	// FO4: hotkeys are DearModdingUI host actions bound in the host's own interface, so the tooltip names no key.
	ui::TooltipText("Master switch for the whole preset.");
	// FO4: the hotkey leaves the preset's switch alone, so its state is shown beside it.
	if (Effects11::GetSingleton()->IsToggled()) {
		ui::Text(enabled ? "Off by hotkey" : "On by hotkey", { .tone = ui::Tone::kWarning, .wrap = true });
	}

	// Overlay and shader panel toggles, right-aligned on the same line
	const char* overlayLabel = showOverlayPanel ? "Hide Overlays" : "Show Overlays";
	const char* panelLabel = showShaderPanel ? "Hide Shader Parameters" : "Show Shader Parameters";
	{
		const ui::Layout panels{ "windows", { ui::Fill(), ui::Fill() } };
		panels.Next();
		if (ui::Button({ .label = overlayLabel, .id = "overlays", .tooltip = "Edit overlay amounts, order and save location." }))
			showOverlayPanel = !showOverlayPanel;
		panels.Next();
		if (ui::Button({ .label = panelLabel, .id = "shaders", .tooltip = "Show or hide the .fx shader parameters." }))
			showShaderPanel = !showShaderPanel;
	}
	const bool reloadNeeded = shaderReloadNeeded || Overlays::Manager::GetSingleton().IsShaderReloadNeeded();
	{
		const ui::Layout actions{ "files", { ui::Fit(), ui::Fit(), ui::Fill() } };
		actions.Next();
		if (ui::Button({ .label = "Save", .tooltip = dirty ? "Save unsaved changes." : "Write the preset, weather and shader settings.", .style = dirty ? ui::ButtonStyle::kPrimary : ui::ButtonStyle::kDefault }))
			Save();
		actions.Next();
		if (ui::Button({ .label = "Revert", .tooltip = "Discard unsaved changes and reload values from disk." }))
			RequestAction(PendingAction::Revert);
		actions.Next();
		if (ui::Button({ .label = "Reload Shaders", .tooltip = "Recompile the .fx files and reload their settings from disk.", .style = reloadNeeded ? ui::ButtonStyle::kPrimary : ui::ButtonStyle::kDefault }))
			RequestAction(PendingAction::ReloadShaders);
	}
	if (reloadNeeded)
		ui::Text("Compile-time options changed. Save, then click Reload Shaders to apply them.", { .tone = ui::Tone::kWarning, .wrap = true });
}

void Effects11Editor::DrawStatus()
{
	auto& settingManager = SettingManager::GetSingleton();
	auto& effectManager = EffectManager::GetSingleton();
	const auto& commonData = effectManager.commonData;

	const ui::Table table{ "status", { .noHeader = true, .columns = { { "Key", ui::Fit() }, { "Value" } } } };
	if (!table)
		return;
	const auto row = [&](const char* a_label) {
		table.Next();
		ui::Text(a_label, { .tone = ui::Tone::kMuted });
		table.Next();
	};
	// Preset
	row("Preset");
	{
		ui::Text(presetPaths.iniDisplay.c_str());
		ui::TooltipText(presetPaths.iniFull.c_str());
		if (const uint32_t failed = effectManager.GetFailedEffectCount()) {
			const auto text = std::format("({} failed)", failed);
			ui::Text(text.c_str(), { .tone = ui::Tone::kError, .wrap = true });
			ui::TooltipText("See the Shader Parameters panel for the compiler errors.");
		}
	}

	// Time of day
	row("Time");
	{
		const float hour = std::clamp(commonData.weather[3], 0.0f, 24.0f);
		const int totalMinutes = static_cast<int>(hour * 60.0f) % (24 * 60);
		ui::Text(std::format("{:02}:{:02}   {}", totalMinutes / 60, totalMinutes % 60, ActivePeriodSummary(true)));
		if (const ui::Tooltip tooltip{}; tooltip) {
			ui::Text("Contribution by period", { .tone = ui::Tone::kMuted });
			for (int period = 0; period < kPeriodCount; ++period) {
				const float weight = PeriodWeight(period);
				if (weight > kActiveWeight)
					ui::Text(std::format("{}  {:.0f}%", PeriodName(period), weight * 100.0f));
				else
					ui::Text(std::format("{}  0%", PeriodName(period)).c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
			}
		}
	}

	// Weather
	row("Weather");
	if (!settingManager.IsWeatherSystemEnabled()) {
		ui::Text("Off, enbseries.ini values only", { .tone = ui::Tone::kMuted, .wrap = true });
		ui::TooltipText("Turn on \"Enable Multiple Weathers\" in the Weather section to use the per-weather files.");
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
		ui::Text(text.c_str());
		ui::TooltipText(
			"The weather file in use. Weathers without a file in _weatherlist.ini use the enbseries.ini values.\n"
			"While weathers blend, edits go to the weather that dominates the blend.");
	}

	// Location
	row("Location");
	ui::Text(IsInterior() ? "Interior" : "Exterior");
}

void Effects11Editor::DrawSearchBar(dmui::TextInputValue& a_filter, const char* a_hint)
{
	ui::TextInput("filter", a_filter, { .hint = a_hint });
	ui::TooltipText("Filter by name.");
}

void Effects11Editor::DrawPeriodFocusCombo()
{
	std::vector<ui::Option<int>> options{
		{ kFocusCurrent, std::format("Current ({})", ActivePeriodSummary(false)), true, "Show the periods contributing to the image." },
		{ kFocusAll, "All periods" }
	};
	for (int period = 0; period < kPeriodCount; ++period) {
		const float weight = PeriodWeight(period);
		const std::string label = weight > kActiveWeight ? std::format("{}  ({:.0f}%)", PeriodName(period), weight * 100.0f) : PeriodName(period);
		options.push_back({ period, label });
	}
	ui::PickChoice({ "period", { .label = "Time of day", .help = "Choose the values to edit. Dimmed periods are inactive." } }, periodFocus, options);
	if (periodFocus >= 0 && !IsPeriodActive(periodFocus)) {
		const auto hint = std::format("{} is not showing right now, so edits to it are not visible yet.", PeriodName(periodFocus));

		ui::Text(hint.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
	}
}

std::vector<const Setting*> Effects11Editor::CollectRows(const std::string& a_category, const char* a_name) const
{
	auto& settingManager = SettingManager::GetSingleton();
	const bool categoryMatches = Effects11UI::ContainsNoCase(a_name, settingsFilter.Text()) || Effects11UI::ContainsNoCase(a_category, settingsFilter.Text());

	std::vector<const Setting*> rows;
	for (const auto& key : settingManager.GetSettingsByCategory(a_category)) {
		// The master switch lives in the toolbar
		if (a_category == "GLOBAL" && key == "UseEffect")
			continue;
		const Setting* setting = settingManager.GetSettingInfo(key, a_category);
		if (!setting || !Effects11UI::HasRendererControl(*setting))
			continue;
		if (!categoryMatches && !Effects11UI::ContainsNoCase(Effects11UI::PrettifyName(key), settingsFilter.Text()) && !Effects11UI::ContainsNoCase(key, settingsFilter.Text()))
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

		ui::Separator();
		ui::Text(GroupName(group));
		for (const auto& section : sections)
			DrawCategory(section.category, section.name.c_str(), section.description, section.rows);
		drewAnything = true;
	}

	if (!drewAnything && !settingsFilter.Text().empty()) {
		const auto text = std::format("No settings match \"{}\".", settingsFilter.Text());
		ui::Text(text.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
	}
}

void Effects11Editor::DrawCategory(const std::string& a_category, const char* a_name, const char* a_description, const std::vector<const Setting*>& a_rows)
{
	auto& settingManager = SettingManager::GetSingleton();
	const bool active = settingManager.IsCategoryEnabled(a_category);
	const bool exteriorOnly = settingManager.IsCategoryExteriorOnly(a_category);
	const bool weatherAware = settingManager.IsWeatherSystemEnabled() && settingManager.CategoryHasWeatherSupport(a_category);

	std::string details = weatherAware ? EditTargetFile(a_category) : "";
	const auto add = [&](std::string_view tag) {
		if (!details.empty())
			details += " / ";
		details += tag;
	};
	if (E11Handoff::IsE11SettingHandedOff(a_category))
		add("Scene");
	if (exteriorOnly && IsInterior())
		add("Exterior only");
	if (!active)
		add("Off");
	const ui::Section section{ a_category, { .title = a_name, .detail = details, .collapsible = settingsFilter.Empty(), .collapsed = settingsFilter.Empty() && a_category != "EFFECT" } };
	if (!section)
		return;
	const ui::Id id{ a_category };
	if (a_description)
		ui::Text(a_description, { .tone = ui::Tone::kMuted, .wrap = true });
	if (exteriorOnly && IsInterior())
		ui::Text("These values only apply outdoors.", { .tone = ui::Tone::kWarning, .wrap = true });
	DrawSceneControl(a_category);
	const bool handedOff = E11Handoff::IsE11SettingHandedOff(a_category);
	if (handedOff)
		ui::Text("Community Shaders controls this feature. The Effects 11 settings below have no effect.", { .tone = ui::Tone::kWarning, .wrap = true });

	if (!active && !handedOff) {
		const auto [dependencyKey, dependencyCategory] = settingManager.GetCategoryDependency(a_category);
		const uint32_t dependencyID = settingManager.GetSettingID(dependencyKey, dependencyCategory);
		ui::Text("This section is switched off, so its values have no effect.", { .tone = ui::Tone::kWarning, .wrap = true });
		if (dependencyID != kInvalidSettingID) {
			bool on = false;
			const auto toggle = Effects11UI::PrettifyName(dependencyKey);
			const ui::Disabled disable{ IsOverlayLocked(dependencyID) };
			if (ui::Toggle("dependency", on, { .label = toggle })) {
				const auto& setting = *settingManager.GetSettingInfo(dependencyID);
				CommitSettingEdit(setting, EditTargetFile(setting.category), false, true);
				dirty = true;
			}
		}
	}

	if (weatherAware && !handedOff)
		DrawCategoryWeatherToggle(a_category);

	for (const auto* setting : a_rows)
		DrawSettingRow(*setting);

	if (a_category == "WEATHER")
		DrawWeatherFileList();

	ui::Spacing();
}

void Effects11Editor::DrawCategoryWeatherToggle(const std::string& a_category)
{
	auto& settingManager = SettingManager::GetSingleton();
	const bool interior = IsInterior();
	if (interior && settingManager.IsCategoryExteriorOnly(a_category))
		return;

	bool perWeather = !(interior ? settingManager.GetIgnoreWeatherSystemInterior(a_category) : settingManager.GetIgnoreWeatherSystem(a_category));
	const char* label = interior ? "Per-weather values indoors" : "Per-weather values";
	if (ui::Toggle("weather", perWeather, { .label = label })) {
		if (interior)
			settingManager.SetIgnoreWeatherSystemInterior(a_category, !perWeather);
		else
			settingManager.SetIgnoreWeatherSystem(a_category, !perWeather);
		dirty = true;
	}
	ui::TooltipText(interior ?
						"Use the current weather file indoors. Turn this off to use enbseries.ini (IgnoreWeatherSystemInterior)." :
						"Use the current weather file. Turn this off to use enbseries.ini in every weather (IgnoreWeatherSystem).");
	const auto target = std::format("Editing {}", EditTargetFile(a_category));
	ui::Text(target.c_str(), { .tone = ui::Tone::kInfo, .wrap = true });
}

void Effects11Editor::DrawWeatherFileList()
{
	const auto& entries = WeatherManager::GetSingleton().GetWeatherEntries();
	const auto label = std::format("Weather files ({})", entries.size());
	// FO4: DearModdingUI has no TreeNodeEx or TreePop; a collapsing header with indented content is the node.
	const ui::Section section{ "weather-files", { .title = label, .collapsible = true, .collapsed = true } };
	if (!section)
		return;
	if (entries.empty()) {
		ui::Text("No weather files are loaded. Weather files are listed in enbseries/_weatherlist.ini.", { .tone = ui::Tone::kMuted, .wrap = true });

	} else {
		const auto& effectManager = EffectManager::GetSingleton();
		const auto current = effectManager.currentWeatherID;
		const auto previous = effectManager.previousWeatherID;

		std::vector<const WeatherManager::WeatherEntry*> sorted;
		sorted.reserve(entries.size());
		for (const auto& [key, entry] : entries)
			sorted.push_back(&entry);
		std::sort(sorted.begin(), sorted.end(), [](auto* a, auto* b) { return a->fileName < b->fileName; });

		if (const ui::Table table{ "files", { .columns = { { "Weather file" }, { "Form IDs" } } } }; table) {
			for (const auto* entry : sorted) {
				const bool isCurrent = std::find(entry->weatherIDs.begin(), entry->weatherIDs.end(), current) != entry->weatherIDs.end();
				const bool isPrevious = !isCurrent && std::find(entry->weatherIDs.begin(), entry->weatherIDs.end(), previous) != entry->weatherIDs.end();

				table.Next();
				if (isCurrent)
					ui::Text(entry->fileName.c_str(), { .tone = ui::Tone::kInfo, .wrap = true });
				else
					ui::Text(entry->fileName.c_str());
				if (isCurrent || isPrevious) {
					ui::Text(isCurrent ? "(current)" : "(previous)", { .tone = ui::Tone::kMuted, .wrap = true });
				}

				table.Next();
				std::string ids;
				for (size_t i = 0; i < entry->weatherIDs.size(); ++i)
					ids += std::format("{}0x{:06X}", i ? ", " : "", entry->weatherIDs[i]);
				ui::Text(ids.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
			}
		}
	}
}

void Effects11Editor::DrawSettingRow(const Setting& a_setting)
{
	auto& settingManager = SettingManager::GetSingleton();
	const std::string name = Effects11UI::PrettifyName(a_setting.key);
	const auto [dependencyMet, editable] = Effects11UI::GetSettingAccess(a_setting);
	auto& overlays = Overlays::Manager::GetSingleton();
	const std::string label = overlays.GetSettingRow(a_setting.id) ? name + OverlayPanel::kOverlaidSuffix : name;

	const ui::Id id{ a_setting.id };
	const ui::Disabled disabled{ !editable };
	switch (a_setting.type) {
	case SettingType::Bool:
		{
			const Effects11UI::PropertyRow row{ label.c_str(), !editable };
			DrawSettingTooltip(a_setting, name, dependencyMet, overlays.GetSettingRow(a_setting.id));
			row.Value();
			bool value = settingManager.GetValue<bool>(a_setting.id, true);
			const bool before = value;
			bool changed = ui::Toggle("value", value).changed;

			if (const auto* effect = EffectForToggle(a_setting); effect && !effect->IsFilePresent()) {
				const auto missing = std::format("{} is not in this preset", effect->GetName());
				ui::Text(missing.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
			}

			if (editable) {
				if (const ui::Popup popup{ "menu", row.Actions(&a_setting) }; popup) {
					const bool defaultValue = std::get_if<bool>(&a_setting.defaultValue) && std::get<bool>(a_setting.defaultValue);
					const auto resetLabel = std::format("{} ({})", "Reset to default", defaultValue ? "On" : "Off");
					if (ui::Selectable(resetLabel.c_str())) {
						value = defaultValue;
						changed = true;
					}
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
			const Effects11UI::PropertyRow row{ label.c_str(), !editable };
			DrawSettingTooltip(a_setting, name, dependencyMet, overlays.GetSettingRow(a_setting.id));
			row.Value();
			float value = settingManager.GetValue<float>(a_setting.id, true);
			const float before = value;
			const int decimals = Effects11UI::DecimalsForStep(a_setting.step);
			const std::string format = Effects11UI::MakeFormat(decimals);
			const auto options = Effects11UI::GetOptions(a_setting);
			bool changed = options.empty() ? Effects11UI::FloatValue("value", &value, a_setting.minValue, a_setting.maxValue, a_setting.step, format.c_str()) :
			                                 SelectOption(value, options);

			if (editable) {
				if (const ui::Popup popup{ "menu", row.Actions(&a_setting) }; popup) {
					const auto* defaultValue = std::get_if<float>(&a_setting.defaultValue);
					if (defaultValue)
						changed |= MenuItemResetFloat(value, *defaultValue, decimals);
					ui::Separator();
					changed |= MenuItemsFloatClipboard(value, a_setting.minValue, a_setting.maxValue, decimals, options);
				}
			}

			if (changed) {
				CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
				dirty = true;
			}
			break;
		}
	case SettingType::TimeOfDay:
		DrawTimeOfDayRows(a_setting, label.c_str(), editable);
		break;
	case SettingType::ColorTimeOfDay:
		DrawColorTimeOfDayRow(a_setting, label.c_str(), editable);
		break;
	}
}

void Effects11Editor::DrawTimeOfDayRows(const Setting& a_setting, const char* a_label, bool a_editable)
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
		const Effects11UI::PropertyRow row{ a_label, true };
		DrawSettingTooltip(a_setting, a_label, Effects11UI::GetSettingAccess(a_setting).dependencyMet, Overlays::Manager::GetSingleton().GetSettingRow(a_setting.id));
		row.Value();
		ui::Text("Not used in this period", { .tone = ui::Tone::kMuted, .wrap = true });
		return;
	}

	bool changed = false;
	for (size_t i = 0; i < periods.size(); ++i) {
		const int period = periods[i];
		const ui::Id id{ period };
		const Effects11UI::PropertyRow row{ i == 0 ? a_label : PeriodName(period), !a_editable || !IsPeriodActive(period) };
		DrawSettingTooltip(a_setting, a_label, Effects11UI::GetSettingAccess(a_setting).dependencyMet, Overlays::Manager::GetSingleton().GetSettingRow(a_setting.id));
		row.Value();
		const std::string format = Effects11UI::MakeFormat(decimals, PeriodName(period));
		changed |= Effects11UI::FloatValue("value", &value.values[period], a_setting.minValue, a_setting.maxValue, a_setting.step, format.c_str());

		if (a_editable) {
			if (const ui::Popup popup{ "menu", row.Actions(&a_setting, period) }; popup) {
				float periodValue = value.values[period];
				ui::Text(PeriodName(period), { .tone = ui::Tone::kMuted, .wrap = true });
				if (defaults && MenuItemResetFloat(periodValue, defaults->values[period], decimals))
					changed = true;
				if (defaults && ui::Selectable("Reset all periods to default")) {
					std::copy_n(defaults->values, kPeriodCount, value.values);
					periodValue = value.values[period];
					changed = true;
				}
				const auto setAll = std::format("Set all periods to {}", FormatFloat(periodValue, decimals));
				if (ui::Selectable(setAll.c_str())) {
					std::fill_n(value.values, applicable, periodValue);
					changed = true;
				}
				ui::Separator();
				if (MenuItemsFloatClipboard(periodValue, a_setting.minValue, a_setting.maxValue, decimals))
					changed = true;
				value.values[period] = periodValue;
			}
		}
	}

	if (changed) {
		CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
		dirty = true;
	}
}

void Effects11Editor::DrawColorTimeOfDayRow(const Setting& a_setting, const char* a_label, bool a_editable)
{
	auto& settingManager = SettingManager::GetSingleton();
	auto value = settingManager.GetValue<ColorTimeOfDayValue>(a_setting.id, true);
	const auto before = value;
	const auto* defaults = std::get_if<ColorTimeOfDayValue>(&a_setting.defaultValue);
	const bool exteriorOnly = settingManager.IsCategoryExteriorOnly(a_setting.category);
	const int applicable = exteriorOnly ? kExteriorPeriodCount : kPeriodCount;
	const ui::Layout row{ "colors", { ui::Fill(0.44f), ui::Fill(0.56f) } };
	row.Next();
	ui::Text(a_label, { .tone = a_editable ? ui::Tone::kInherit : ui::Tone::kMuted, .wrap = true });
	DrawSettingTooltip(a_setting, a_label, Effects11UI::GetSettingAccess(a_setting).dependencyMet, Overlays::Manager::GetSingleton().GetSettingRow(a_setting.id));
	row.Next();
	std::array<DMUI_LayoutCell, kPeriodCount> cells{};
	cells.fill(ui::Fill());
	const ui::Layout swatches{ "periods", std::span{ cells }.first(applicable) };
	bool changed = false;
	for (int period = 0; period < applicable; ++period) {
		swatches.Next();
		const ui::Id id{ period };
		const auto weight = PeriodWeight(period);
		const auto& color = value.values[period];
		const float sample[]{ color.x, color.y, color.z };
		const auto swatch = Effects11UI::Swatch(sample, IsPeriodFocused(period) ? 1.f : kInactiveAlpha,
			weight > kActiveWeight ? weight : 0.f);
		if (const ui::Tooltip tooltip{}; tooltip) {
			ui::Text(std::format("{}  ({:.0f}%)", PeriodName(period), weight * 100.0f));
			ui::Text(FormatColor(value.values[period]).c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
		}
		if (!a_editable)
			continue;
		if (const ui::Popup popup{ "period", Effects11UI::PopupState(&a_setting, period, swatch.pressed) }; popup) {
			ui::Text(PeriodName(period), { .tone = ui::Tone::kMuted, .wrap = true });
			float rgb[3] = { value.values[period].x, value.values[period].y, value.values[period].z };
			if (Effects11UI::ColorValue("rgb", rgb, 3, true)) {
				value.values[period] = { rgb[0], rgb[1], rgb[2] };
				changed = true;
			}
			ui::Separator();
			if (defaults && ui::Selectable("Reset to default")) {
				value.values[period] = defaults->values[period];
				changed = true;
			}
			if (defaults && ui::Selectable("Reset all periods to default")) {
				std::copy_n(defaults->values, kPeriodCount, value.values);
				changed = true;
			}
			if (ui::Selectable("Use this color for all periods")) {
				std::fill_n(value.values, applicable, value.values[period]);
				changed = true;
			}
			ui::Separator();
			if (ui::Selectable("Copy")) {
				const float copy[3] = { value.values[period].x, value.values[period].y, value.values[period].z };
				Effects11UI::Clipboard::SetColor(copy);
			}
			if (ui::Button({ .label = "Paste", .enabled = Effects11UI::Clipboard::HasColor() })) {
				float paste[3];
				Effects11UI::Clipboard::GetColor(paste);
				value.values[period] = { paste[0], paste[1], paste[2] };
				changed = true;
			}
		}
	}

	if (changed) {
		CommitSettingEdit(a_setting, EditTargetFile(a_setting.category), before, value);
		dirty = true;
	}
}

void Effects11Editor::DrawSettingTooltip(const Setting& a_setting, const std::string& a_name, bool a_dependencyMet, const Overlays::RowInfo* a_overlayRow)
{
	const ui::Tooltip tooltip{};
	if (!tooltip)
		return;
	auto& settingManager = SettingManager::GetSingleton();

	ui::Text(a_name.c_str());
	ui::Text(std::format("[{}] {}", a_setting.category, a_setting.key).c_str(), { .tone = ui::Tone::kMuted, .wrap = true });

	const int decimals = Effects11UI::DecimalsForStep(a_setting.step);
	switch (a_setting.type) {
	case SettingType::Bool:
		if (const auto* defaultValue = std::get_if<bool>(&a_setting.defaultValue))
			ui::Text(std::format("Default {}", *defaultValue ? "On" : "Off"));
		break;
	case SettingType::Float:
		if (Effects11UI::GetOptions(a_setting).empty())
			ui::Text(std::format("Range {} to {}", FormatFloat(a_setting.minValue, decimals).c_str(), FormatFloat(a_setting.maxValue, decimals).c_str()));
		if (const auto* defaultValue = std::get_if<float>(&a_setting.defaultValue))
			ui::Text(std::format("Default {}", FormatFloat(*defaultValue, decimals).c_str()));
		break;
	case SettingType::TimeOfDay:
		ui::Text(std::format("Range {} to {}", FormatFloat(a_setting.minValue, decimals).c_str(), FormatFloat(a_setting.maxValue, decimals).c_str()));
		if (const auto* defaultValue = std::get_if<TimeOfDayValue>(&a_setting.defaultValue))
			ui::Text(std::format("Default {}", FormatFloat(defaultValue->values[0], decimals).c_str()));
		ui::Text(std::format("In effect now {}", FormatFloat(settingManager.GetInterpolatedTimeOfDayValue(a_setting.key, a_setting.category), decimals).c_str()));
		break;
	case SettingType::ColorTimeOfDay:
		ui::Text(std::format("In effect now {}", FormatColor(settingManager.GetInterpolatedColorTimeOfDayValue(a_setting.key, a_setting.category)).c_str()));
		break;
	}

	const auto& overlayTarget = Overlays::Manager::GetSingleton().GetEditTarget();
	const std::string file = !overlayTarget.empty()      ? overlayTarget :
	                         a_setting.hasWeatherSupport ? EditTargetFile(a_setting.category) :
	                                                       std::string(PresetManager::kEnbSeriesIniName);
	const auto savedTo = std::format("Saved to {}", file);
	ui::Text(savedTo.c_str(), { .tone = ui::Tone::kInfo, .wrap = true });

	if (!a_dependencyMet) {
		const auto needs = std::format("Turn on \"{}\" to use this.", Effects11UI::PrettifyName(a_setting.dependsOnKey));
		ui::Text(needs.c_str(), { .tone = ui::Tone::kWarning, .wrap = true });
	}
	if (a_overlayRow)
		OverlayPanel::DrawRowTooltip(*a_overlayRow);
	// FO4: the context menu opens from the row's button, not a right-click.
	ui::Text("Use a value's ... button for reset, copy and paste.", { .tone = ui::Tone::kMuted, .wrap = true });
}

// Shader window

void Effects11Editor::DrawShaderWindow()
{
	bool keepOpen = true;
	if (const ui::Panel body{ "parameters", { .scrollable = true } }; body) {
		Effects11UI::WindowTitle("Shader Parameters", keepOpen);
		DrawSearchBar(shaderFilter, "Search parameters...");
		DrawPeriodFocusCombo();

		if (hiddenPeriodParameters > 0 && periodFocus != kFocusAll) {
			const auto hidden = std::format("{} time-of-day parameters are hidden by the Time of day filter.", hiddenPeriodParameters);

			ui::Text(hidden.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });

			// FO4: DearModdingUI has no SmallButton.
			if (ui::Button({ .label = "Show all periods" }))
				periodFocus = kFocusAll;
		}
		ui::Spacing();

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
			view.filter = shaderFilter.Text();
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

		if (!shaderFilter.Text().empty() && totals.drawn == 0) {
			const auto text = std::format("No parameters match \"{}\".", shaderFilter.Text());
			ui::Text(text.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
		}
		if (!missing.empty()) {
			ui::Spacing();
			const auto text = std::format("Missing from this preset ({})", missing);

			ui::Text(text.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
		}

		if (totals.changed)
			dirty = true;
		// An edit taken by an overlay is tracked by the overlay manager's own flag
		if (totals.compileTimeChanged && Overlays::Manager::GetSingleton().GetEditTarget().empty())
			shaderReloadNeeded = true;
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
	const bool nameMatches = Effects11UI::ContainsNoCase(a_friendlyName, shaderFilter.Text()) || Effects11UI::ContainsNoCase(fileName, shaderFilter.Text());

	// While searching, only list files with a match (errors always stay visible)
	if (!failed && !nameMatches && !EffectHasMatches(a_effect, shaderFilter.Text()))
		return;

	const ui::Id id{ fileName };
	const bool hasToggle = a_enableSettingID != kInvalidSettingID;
	const bool enabled = !hasToggle || settingManager.GetValue<bool>(a_enableSettingID);
	const auto status = failed ? fileName + " (failed to compile)" : enabled ? fileName :
	                                                                           fileName + " (off)";
	if (hasToggle) {
		const ui::Disabled disable{ IsOverlayLocked(a_enableSettingID) };
		bool toggle = enabled;
		if (ui::Toggle("enabled", toggle, { .label = std::format("Run {}", fileName) })) {
			const auto& setting = *settingManager.GetSettingInfo(a_enableSettingID);
			CommitSettingEdit(setting, EditTargetFile(setting.category), enabled, toggle);
			dirty = true;
		}
		ui::TooltipText("This also changes the switch in the Effects section.");
	}

	const bool filtered = !shaderFilter.Text().empty();
	const ui::Section section{ filtered ? "matches" : "effect", { .title = a_friendlyName, .detail = status, .collapsible = !filtered, .collapsed = !filtered && &a_effect != &EffectManager::GetSingleton().enbEffect } };
	if (section) {
		if (failed) {
			for (const auto& error : a_effect.GetErrors())
				ui::Text(error.c_str(), { .tone = ui::Tone::kError, .wrap = true });
			if (ui::Button({ .label = "Copy errors" })) {
				std::string all;
				for (const auto& error : a_effect.GetErrors())
					all += error + "\n";
				ui::SetClipboardText(all);
			}
		} else {
#ifdef ENABLE_ENB_EXTENDER
			UITree::ViewOptions view;
			ConfigureOverlayView(view);
			view.filter = nameMatches ? std::string_view{} : std::string_view{ shaderFilter.Text() };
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
		ui::Spacing();
	} else if (nameMatches || failed) {
		a_totals.drawn++;
	}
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
	if (!PresetManager::GetSingleton().RevertActive())
		return false;
	dirty = false;
	shaderReloadNeeded = false;
	return true;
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
	if (pendingAction == PendingAction::None)
		return;
	const ui::Popup popup{ "unsaved", openPendingPopup };
	if (!popup) {
		if (!openPendingPopup)
			pendingAction = PendingAction::None;
		return;
	}
	ui::Text("Unsaved changes", { .tone = ui::Tone::kWarning });
	const bool reload = pendingAction == PendingAction::ReloadShaders;
	const char* reloadBody = "Reloading shaders reads every value from disk again.\nWhat should happen to your unsaved changes?";
	const char* revertBody = "Reverting discards all unsaved changes.";
	ui::Text(reload ? reloadBody : revertBody);
	ui::Spacing();

	auto finish = [this]() {
		pendingAction = PendingAction::None;
		openPendingPopup = false;
	};

	if (reload) {
		if (ui::Button({ .label = "Save and reload", .style = ui::ButtonStyle::kPrimary })) {
			if (Save())
				ReloadShaders();
			finish();
		}
	}
	if (ui::Button({ .label = reload ? "Reload without saving" : "Discard changes" })) {
		if (reload)
			ReloadShaders();
		else
			Revert();
		finish();
	}

	if (ui::Button({ .label = "Cancel" }))
		finish();
}

// Launcher on the feature page

void Effects11Editor::DrawLauncher()
{
	auto& effectManager = EffectManager::GetSingleton();
	auto& settingManager = SettingManager::GetSingleton();
	const bool presetLoaded = effectManager.IsPresetLoaded();

	if (presetLoaded)
		ui::Text("Preset loaded", { .tone = ui::Tone::kSuccess, .wrap = true });
	else
		ui::Text("No preset loaded", { .tone = ui::Tone::kWarning, .wrap = true });

	if (presetPaths.iniFull.empty())
		RefreshPresetPaths();
	ui::Text(presetPaths.iniDisplay.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
	ui::TooltipText(presetPaths.iniFull.c_str());
	ui::Spacing();

	DrawPresetSelector();

	if (ui::Button({ .label = IsOpen() ? "Close Effects 11 Editor" : "Open Effects 11 Editor" }))
		Toggle();
	if (dirty && ui::Button({ .label = "Save", .tooltip = "Save the changes to this preset.", .style = ui::ButtonStyle::kPrimary }))
		Save();
	ui::Separator();
	const auto* feature = Effects11::GetSingleton();
	if (presetLoaded && !feature->IsEnabled())
		ui::Text("Turn on Effects 11 to see your changes.", { .tone = ui::Tone::kWarning, .wrap = true });
	else if (presetLoaded && !feature->IsUseEffectEnabled())
		ui::Text(feature->IsToggled() ? "The Effects 11 hotkey has switched off this preset." : "UseEffect is off in this preset.", { .tone = ui::Tone::kWarning, .wrap = true });
	ui::Text("The editor opens over the game. Press Esc to close it.", { .tone = ui::Tone::kMuted, .wrap = true });
	if (!effectManager.enbEffect.IsFilePresent())
		return;

	// FO4: DearModdingUI has no SeparatorText; a separator and a line of text stand for it.
	ui::Separator();
	ui::Text("Shader files");
	const ui::Table table{ "files", { .columns = { { "File" }, { "Status" } } } };
	if (!table)
		return;
	for (const auto& file : GetEffectFiles()) {
		table.Next();
		ui::Text(file.effect->GetName().c_str());
		table.Next();
		if (!file.effect->IsFilePresent()) {
			ui::Text("Not in preset", { .tone = ui::Tone::kMuted, .wrap = true });
		} else if (!file.effect->GetErrors().empty()) {
			ui::Text("Failed to compile", { .tone = ui::Tone::kError, .wrap = true });
			if (const ui::Tooltip tooltip{}; tooltip) {
				for (const auto& error : file.effect->GetErrors())
					ui::Text(error.c_str());
			}
		} else if (file.enableSettingID != kInvalidSettingID && !settingManager.GetValue<bool>(file.enableSettingID)) {
			ui::Text("Loaded, switched off", { .tone = ui::Tone::kMuted, .wrap = true });
		} else {
			ui::Text("Loaded", { .tone = ui::Tone::kSuccess, .wrap = true });
		}
	}
}

// FO4: addition. Skyrim lists and switches Effects 11 presets on its unified Presets page, which F4CS does not have,
// so the feature page carries the selector, with rescan and reload.
void Effects11Editor::DrawPresetSelector()
{
	auto& presetManager = PresetManager::GetSingleton();
	const auto& presets = presetManager.GetPresets();
	const auto& activeId = presetManager.GetActivePresetId();

	std::vector<ui::Option<std::string>> choices;
	for (const auto& preset : presets) {
		auto label = preset.valid ? preset.displayName : std::format("{} ({})", preset.displayName, preset.invalidReason);
		choices.push_back({ preset.id, std::move(label), preset.valid, preset.invalidReason });
	}
	auto selected = activeId;
	if (ui::PickChoice({ "preset", { .label = "Preset", .help = "Select a standalone preset in Effects11/Presets, a pack in Presets or a legacy installation in the game folder or Data." } }, selected, choices)) {
		// Choosing the active preset again reads nothing from disk, so its unsaved changes stay
		const bool reloads = selected != activeId;
		const bool saveFirst = reloads && dirty;
		if ((!saveFirst || Save()) && presetManager.SwitchPreset(selected, !saveFirst)) {
			// ApplyPreset reads this setting at the next frame and on subsequent launches.
			Effects11::GetSingleton()->StorePreset(selected);
			if (reloads) {
				dirty = false;
				shaderReloadNeeded = false;
			}
		}
		RefreshPresetPaths();
	}

	if (ui::Button({ .label = "Rescan" })) {
		const auto previousId = activeId;
		if (presetManager.Rescan()) {
			if (activeId != previousId)
				Effects11::GetSingleton()->StorePreset(activeId);
			dirty = false;
			shaderReloadNeeded = false;
		}
		RefreshPresetPaths();
	}
	ui::TooltipText("Look for presets on disk again.");

	{
		const ui::Disabled disable{ dirty };
		if (ui::Button({ .label = "Reload" })) {
			if (presetManager.ReloadActive())
				shaderReloadNeeded = false;
			RefreshPresetPaths();
		}
	}
	ui::TooltipText(dirty ? "Save or revert your changes first." : "Read the active preset from disk and recompile its shaders.");

	const auto& effectManager = EffectManager::GetSingleton();
	if (!presetManager.GetSwitchError().empty())
		ui::Text(presetManager.GetSwitchError().c_str(), { .tone = ui::Tone::kError, .wrap = true });
	else if (const auto failure = effectManager.GetFailure(); !failure.empty())
		ui::Text(failure.c_str(), { .tone = ui::Tone::kError, .wrap = true });
	ui::Spacing();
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
