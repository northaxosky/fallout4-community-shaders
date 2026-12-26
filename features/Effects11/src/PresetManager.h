#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "PresetIni.h"
#include "SceneHandoff.h"

struct PresetEdit
{
	std::string section;
	std::string key;
	std::string value;
};

// FO4: a preset's files stay as its author shipped them, so what Skyrim writes into the preset is kept as overrides in one ini
// per preset under Documents ([section] for enbseries.ini and <effect>.fx.ini keys, [weatherNNN.section] for the weather
// file of that _weatherlist.ini section), and is read over the author's values.
// Each save publishes one batch of changes after the override file has been replaced.
class PresetOverrides
{
public:
	void Load(const std::filesystem::path& a_path, const std::filesystem::path& a_seriesPath);
	void Swap(PresetOverrides& a_other);

	unsigned long ReadString(const char* a_section, const char* a_key, const char* a_default, char* a_buffer, unsigned long a_size, const PresetIni& a_file) const;
	unsigned int ReadInt(const char* a_section, const char* a_key, int a_default, const PresetIni& a_file) const;
	/** @brief Whether the user saved a value for any section of a weather file. */
	bool HasWeather(const std::filesystem::path& a_file) const;
	bool Has(const std::filesystem::path& a_file, std::string_view a_section) const;
	void CollectKeys(const std::filesystem::path& a_file, std::string_view a_section, std::unordered_set<std::string>& a_keys) const;

	bool Save(const std::filesystem::path& a_file, const std::vector<PresetEdit>& a_edits);

	/** @brief An explicit per-pack choice. A missing or unrecognised value leaves the pack in control. */
	std::optional<bool> GetSceneControl(E11Handoff::Feature a_feature) const;
	bool WriteSceneControl(E11Handoff::Feature a_feature, std::optional<bool> a_value);

private:
	using SectionTable = std::map<std::string, std::map<std::string, std::string>>;
	bool ReadSections(SectionTable& a_sections) const;
	bool WriteSections(const SectionTable& a_sections) const;
	std::string SectionFor(const std::filesystem::path& a_file, std::string_view a_section) const;
	const std::string* Find(const std::filesystem::path& a_file, std::string_view a_section, std::string_view a_key) const;

	mutable std::mutex mutex;
	std::filesystem::path path;
	std::filesystem::path seriesPath;
	SectionTable sections;
	std::map<std::wstring, std::string> weatherSections;
	bool readable = true;
};

/** @brief Resolves the active ENBSeries root: the Legacy install, a library preset or a unified pack.
 *  Hotswap only redirects the paths it returns, so the Legacy install is never copied or modified. */
class PresetManager
{
public:
	/** @brief Empty string identifies the Legacy (root / Data) install. */
	static constexpr const char* kLegacyPresetId = "";
	static constexpr std::string_view kUnifiedPackIdPrefix = "pack:";

	static constexpr const char* kEnbSeriesDirName = "enbseries";
	static constexpr const char* kEnbSeriesIniName = "enbseries.ini";
	/** @brief Required FX file for a valid library preset (matches ENBEffect::GetName()). */
	static constexpr const char* kRequiredEffectFile = "enbeffect.fx";

	/** @brief One discovered preset, valid or not. */
	struct PresetInfo
	{
		std::string id;  ///< Empty for Legacy, folder name for the library, pack:<folder> for a unified pack.
		std::string displayName;
		std::filesystem::path rootPath;  ///< Contains enbseries.ini + enbseries/
		bool valid = true;
		std::string invalidReason;
		bool isLegacy = false;
		bool isUnifiedPack = false;
		std::filesystem::path packBase;  ///< Canonical Effects11 root when the pack was discovered.
		nlohmann::json sceneControl;
	};

	static PresetManager& GetSingleton();

	/** @brief Active preset's enbseries directory (library or Legacy). */
	std::filesystem::path GetENBSeriesPath() const;
	/** @brief The directory containing the active preset's enbeffect.fx and its other stages. */
	std::filesystem::path GetEffectDirectory() const;
	/** @brief Resolves a relative asset inside the effect directory. Returns an empty path if it escapes. */
	static std::filesystem::path ResolveAssetPath(const std::filesystem::path& directory, const std::filesystem::path& name);
	/** @brief Checks a pack file against the discovered root immediately before reading it. Throws on escape. */
	std::filesystem::path ResolvePresetFile(const std::filesystem::path& path) const;
	/** @brief An input under enbseries, checked for the active pack. */
	std::filesystem::path GetSeriesFile(const std::filesystem::path& name) const;
	/** @brief Active preset's enbseries.ini path (library or Legacy). */
	std::filesystem::path GetENBSeriesIniPath() const;

	// FO4: the active preset's overrides sit under Documents/My Games/<save folder>/F4SE/FO4CommunityShaders/Effects11/Overrides as
	// Game, Data, Effects11/<folder> or Presets/<pack>. Add ".ini" for the overrides file. The folder holds the overlay files.
	std::filesystem::path GetOverridesFolder() const;
	PresetOverrides& GetOverrides() { return overrides; }
	void LoadOverrides();

	/** @brief Only a loaded unified pack has persistent scene controls. */
	bool IsUnifiedPackActive() const;
	/** @brief Applies the current pack's defaults and user choices without reloading shaders. */
	void LoadSceneControl();
	/** @brief Saves one choice immediately. An empty value restores the pack default. */
	bool SetSceneControl(E11Handoff::Feature feature, std::optional<bool> handedOff);
	bool HasSceneControlError(E11Handoff::Feature feature) const { return sceneControlError == feature; }

	/** @brief Rescans Legacy, library and unified pack folders and repairs an invalid active selection. */
	void DiscoverPresets();
	/**
	 * @brief Lists Legacy first (invalid when not installed), then library presets and unified packs sorted by name.
	 *        Leaves the discovered list and the selection alone.
	 */
	std::vector<PresetInfo> ScanPresets() const;
	/** @brief Every preset found by the last DiscoverPresets. */
	const std::vector<PresetInfo>& GetPresets() const { return presets; }

	/** @brief The selected preset's id; kLegacyPresetId for Legacy. */
	const std::string& GetActivePresetId() const { return activePresetId; }

	/** @brief Selects the first valid library preset, falling back to Legacy when none exists. */
	void SelectDefaultPreset();

	// FO4: without a stored choice the feature starts with the Legacy install when there is one, which Skyrim's default passes over.
	/** @brief The first valid preset, Legacy first; kLegacyPresetId when there is none. */
	std::string GetDefaultPresetId() const;

	/** @brief Selects a discovered preset without reloading FX.
	 *  @return False if the id is unknown or invalid. */
	bool SetActivePreset(const std::string& id);

	/** @brief Whether an enbseries.ini and enbseries/ exist under Data or the game root. */
	bool HasLegacyInstall() const;
	/** @brief Whether the Legacy install is the active preset. */
	bool IsLegacyActive() const { return activePresetId == kLegacyPresetId; }
	/** @brief Absolute Legacy enbseries.ini path. */
	std::filesystem::path GetLegacyENBSeriesIniPath() const;

	/** @brief Hotswap: optionally saves the current preset, then reloads settings and weather and recompiles
	 *         ENB FX for id. Does not clear the Community Shaders shader cache. */
	// FO4: a preset that does not load gives way to the one that was running.
	/** @return False when id was not selected; GetSwitchError says why. */
	bool SwitchPreset(const std::string& id, bool saveCurrent = true);
	/** @brief Why the last SwitchPreset or Rescan failed; empty when it did not. */
	const std::string& GetSwitchError() const { return switchError; }

	/** @brief Reloads settings and weather and recompiles ENB FX for the active preset. @return False when it did not load. */
	bool ReloadActive() { return LoadActive(false); }
	/** @brief Discards unsaved edits without recompiling the current shaders. */
	bool RevertActive();

	// FO4: addition for the feature page.
	/** @brief Refreshes pack metadata. If the active preset disappeared, saves its edits and tries each replacement.
	 *  @return Whether a preset loaded. A metadata-only refresh leaves pending edits alone. */
	bool Rescan();

	/** @brief Checks for enbseries.ini, the enbseries folder and enbeffect.fx in either supported location. */
	static bool ValidateLibraryPreset(const std::filesystem::path& presetRoot, std::string& outReason);

	/** @brief Folder that currently holds the active enbseries.ini + enbseries/ (library or Legacy). */
	std::filesystem::path GetActivePresetRoot() const;

private:
	/** @brief Whether the Legacy install lives under Data rather than the game root. */
	bool UseDataFolder() const;
	/** @brief Absolute Legacy enbseries directory. */
	std::filesystem::path GetLegacyENBSeriesPath() const;

	/** @brief Library preset root when a valid non-Legacy preset is active; empty otherwise. */
	std::filesystem::path GetActiveLibraryRoot() const;

	/** @brief Whether the ini exists and the series folder is a directory. */
	static bool IsValidEnbSeriesLayout(const std::filesystem::path& iniPath, const std::filesystem::path& seriesDir);
	/** @brief The id, or "Legacy" for the empty Legacy id. */
	static std::string FormatPresetIdForLog(const std::string& id);

	/** @brief The discovered preset with this id, or null. */
	const PresetInfo* FindPreset(const std::string& id) const;
	/** @brief Keeps a valid selection, else applies SelectDefaultPreset. */
	void EnsureDefaultSelection();
	/** @brief Preserves the current chain during a reload or while trying a replacement on rescan. */
	bool LoadActive(bool keepCurrent);
	/** @brief The pack's Effects11 payload, or an empty path when it has none. */
	static std::filesystem::path ResolveEffects11Root(const std::filesystem::path& packRoot, PresetInfo& info);
	/** @brief Adds each preset folder under a CommunityShaders subfolder, across the VFS and real mod roots. */
	static void ScanLibraryDirectory(const std::filesystem::path& relativePath, bool unifiedPacks, std::vector<PresetInfo>& out);

	std::vector<PresetInfo> presets;
	PresetOverrides overrides;
	std::string activePresetId = kLegacyPresetId;
	std::string switchError;
	std::optional<E11Handoff::Feature> sceneControlError;
	std::filesystem::path loadedSeries;
	std::string loadedPackId;
	bool discovered = false;
};
