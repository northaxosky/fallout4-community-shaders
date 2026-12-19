#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

// FO4: a preset's files stay as its author shipped them, so what Skyrim writes into the preset is kept as overrides in one ini
// per preset under Documents, in the earlier FO4 host's format ([section] for enbseries.ini and <effect>.fx.ini keys,
// [weatherNNN.section] for the weather file of that _weatherlist.ini section), and is read over the author's values.
// ReadString, ReadInt and WriteString stand where Skyrim calls the Win32 profile functions on a preset file; Save stands for the flush.
class PresetOverrides
{
public:
	void Load(const std::filesystem::path& a_path, const std::filesystem::path& a_seriesPath);

	unsigned long ReadString(const char* a_section, const char* a_key, const char* a_default, char* a_buffer, unsigned long a_size, const char* a_file) const;
	unsigned int ReadInt(const char* a_section, const char* a_key, int a_default, const char* a_file) const;
	bool Has(const std::filesystem::path& a_file, std::string_view a_section) const;
	void CollectKeys(const std::filesystem::path& a_file, std::string_view a_section, std::unordered_set<std::string>& a_keys) const;

	bool WriteString(const char* a_section, const char* a_key, const char* a_value, const char* a_file);
	bool Save();

	bool ApplyTo(const std::filesystem::path& a_presetRoot) const;

private:
	std::string SectionFor(const std::filesystem::path& a_file, std::string_view a_section) const;
	const std::string* Find(const std::filesystem::path& a_file, std::string_view a_section, std::string_view a_key) const;

	mutable std::mutex mutex;
	std::filesystem::path path;
	std::filesystem::path seriesPath;
	std::map<std::string, std::map<std::string, std::string>> sections;
	std::map<std::wstring, std::string> weatherSections;
	bool readable = true;
	bool dirty = false;
};

/** @brief Resolves the active ENBSeries root: the Legacy install or a library preset.
 *  Hotswap only redirects the paths it returns, so the Legacy install is never copied or modified. */
class PresetManager
{
public:
	/** @brief Empty string identifies the Legacy (root / Data) install. */
	static constexpr const char* kLegacyPresetId = "";

	static constexpr const char* kEnbSeriesDirName = "enbseries";
	static constexpr const char* kEnbSeriesIniName = "enbseries.ini";
	/** @brief Required FX file for a valid library preset (matches ENBEffect::GetName()). */
	static constexpr const char* kRequiredEffectFile = "enbeffect.fx";

	/** @brief One discovered preset, valid or not. */
	struct PresetInfo
	{
		std::string id;  ///< Empty for Legacy; folder name for library
		std::string displayName;
		std::filesystem::path rootPath;  ///< Contains enbseries.ini + enbseries/
		bool valid = true;
		std::string invalidReason;
		bool isLegacy = false;
	};

	static PresetManager& GetSingleton();

	/** @brief Active preset's enbseries directory (library or Legacy). */
	std::filesystem::path GetENBSeriesPath() const;
	/** @brief Active preset's enbseries.ini path (library or Legacy). */
	std::filesystem::path GetENBSeriesIniPath() const;

	// FO4: the active preset's overrides sit under Documents/My Games/<save folder>/F4SE/FO4CommunityShaders/Effects11/Overrides as
	// Game, Data or Effects11/<preset folder>: that path plus ".ini" is the overrides file, and the folder itself holds the user's overlay files.
	std::filesystem::path GetOverridesFolder() const;
	PresetOverrides& GetOverrides() { return overrides; }
	void LoadOverrides();

	/** @brief Rescans Legacy and library folders and repairs an invalid active selection. */
	void DiscoverPresets();
	/**
	 * @brief Lists Legacy first (invalid when not installed), then library presets, sorted by name.
	 *        Leaves the discovered list and the selection alone.
	 */
	std::vector<PresetInfo> ScanPresets() const;
	/** @brief Every preset found by the last DiscoverPresets. */
	const std::vector<PresetInfo>& GetPresets() const { return presets; }

	/** @brief The selected preset's id; kLegacyPresetId for Legacy. */
	const std::string& GetActivePresetId() const { return activePresetId; }

	/** @brief Selects the first valid library preset, falling back to Legacy when none exists. */
	void SelectDefaultPreset();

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
	bool SwitchPreset(const std::string& id, bool saveCurrent = true);

	/** @brief Reloads settings and weather and recompiles ENB FX for the active preset. */
	void ReloadActive();

	/** @brief Whether presetRoot has enbseries.ini and enbseries/enbeffect.fx; outReason says what is missing. */
	static bool ValidateLibraryPreset(const std::filesystem::path& presetRoot, std::string& outReason);

	/** @brief Folder that currently holds the active enbseries.ini + enbseries/ (library or Legacy). */
	std::filesystem::path GetActivePresetRoot() const;

	/** @brief Whether the active selection has a valid ENBSeries layout that can be exported. */
	bool CanExportActivePreset() const;

	/**
	 * @brief Saves the live ENB settings (optional) and copies enbseries.ini + enbseries/ into destRoot.
	 *  Only those ENB files are copied, never the whole Legacy game/Data root. No-ops when source == dest.
	 */
	bool ExportActivePresetTo(const std::filesystem::path& destRoot, bool saveCurrent = true);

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
	/** @brief Adds each preset folder under a CommunityShaders subfolder, across the VFS and real mod roots. */
	static void ScanLibraryDirectory(const std::filesystem::path& relativePath, std::vector<PresetInfo>& out);

	std::vector<PresetInfo> presets;
	PresetOverrides overrides;
	std::string activePresetId = kLegacyPresetId;
	bool discovered = false;
};
