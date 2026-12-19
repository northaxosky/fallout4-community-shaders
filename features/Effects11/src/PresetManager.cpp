#include "PresetManager.h"

#include "EffectManager.h"
#include "Overlays/PresetOverlays.h"
#include "SettingManager.h"
#include "Utils/F4SEUserDirectory.h"
#include "Utils/FileSystem.h"
#include "Utils/Format.h"

#include <algorithm>
#include <format>
#include <fstream>

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");

	std::string Trim(std::string a_text)
	{
		constexpr auto spaces = " \r\n\t";
		a_text.erase(a_text.find_last_not_of(spaces) + 1);
		a_text.erase(0, a_text.find_first_not_of(spaces));
		return a_text;
	}

	std::string NormaliseKey(std::string a_key)
	{
		std::string result;
		for (char c : Util::ToLower(Trim(std::move(a_key)))) {
			if (c == '.')
				while (!result.empty() && (result.back() == ' ' || result.back() == '\t'))
					result.pop_back();
			if ((c != ' ' && c != '\t') || result.empty() || result.back() != '.')
				result += c;
		}
		return result;
	}

	std::wstring FileKey(const std::filesystem::path& a_file)
	{
		auto key = a_file.lexically_normal().generic_wstring();
		std::transform(key.begin(), key.end(), key.begin(), ::towlower);
		return key;
	}
}

void PresetOverrides::Load(const std::filesystem::path& a_path, const std::filesystem::path& a_seriesPath)
{
	std::scoped_lock lock(mutex);
	path = a_path;
	seriesPath = a_seriesPath;
	sections.clear();
	weatherSections.clear();
	readable = true;
	dirty = false;

	std::error_code ec;
	std::ifstream file(path);
	if (!file && std::filesystem::exists(path, ec))
		readable = false;
	std::string section;
	for (std::string line; std::getline(file, line);) {
		if (line.starts_with("\xEF\xBB\xBF"))
			line.erase(0, 3);
		const auto comment = line.find("//");
		if (comment != line.npos && (comment == 0 || line[comment - 1] == ' ' || line[comment - 1] == '\t'))
			line.erase(comment);
		line = Trim(line.substr(0, line.find(';')));
		if (line.empty() || line.starts_with('#'))
			continue;
		if (line.front() == '[' && line.back() == ']') {
			section = Util::ToLower(Trim(line.substr(1, line.size() - 2)));
		} else if (const auto pos = line.find('='); pos != std::string::npos) {
			auto value = Trim(line.substr(pos + 1));
			if (value.size() > 1 && (value.front() == '"' || value.front() == '\'') && value.front() == value.back())
				value = Trim(value.substr(1, value.size() - 2));
			sections[section][NormaliseKey(line.substr(0, pos))] = std::move(value);
		}
	}
	if (file.bad())
		readable = false;
	if (!readable) {
		sections.clear();
		L->error("[Effects11] Could not read the preset overrides '{}'; they are left untouched and nothing is saved over them", Util::PathHelpers::ToUtf8(path));
	}

	const auto list = (seriesPath / "_weatherlist.ini").string();
	std::vector<char> names(32768);
	GetPrivateProfileSectionNamesA(names.data(), static_cast<DWORD>(names.size()), list.c_str());
	for (const char* name = names.data(); *name; name += strlen(name) + 1) {
		char fileName[MAX_PATH] = {};
		char weatherIDs[1024] = {};
		if (_strnicmp(name, "WEATHER", 7) == 0 && GetPrivateProfileStringA(name, "FileName", "", fileName, MAX_PATH, list.c_str()) &&
			GetPrivateProfileStringA(name, "WeatherIDs", "", weatherIDs, sizeof(weatherIDs), list.c_str()))
			weatherSections.try_emplace(FileKey(seriesPath / fileName), Util::ToLower(name));
	}
}

std::string PresetOverrides::SectionFor(const std::filesystem::path& a_file, std::string_view a_section) const
{
	auto section = Util::ToLower(Trim(std::string(a_section)));
	const auto weather = weatherSections.find(FileKey(a_file));
	return weather != weatherSections.end() ? weather->second + "." + section : section;
}

const std::string* PresetOverrides::Find(const std::filesystem::path& a_file, std::string_view a_section, std::string_view a_key) const
{
	const auto entries = sections.find(SectionFor(a_file, a_section));
	if (entries == sections.end())
		return nullptr;
	const auto value = entries->second.find(NormaliseKey(std::string(a_key)));
	return value != entries->second.end() ? &value->second : nullptr;
}

unsigned long PresetOverrides::ReadString(const char* a_section, const char* a_key, const char* a_default, char* a_buffer, unsigned long a_size, const char* a_file) const
{
	{
		std::scoped_lock lock(mutex);
		if (const auto* value = sections.empty() || !a_key ? nullptr : Find(a_file, a_section, a_key)) {
			const auto length = static_cast<unsigned long>(value->copy(a_buffer, a_size - 1));
			a_buffer[length] = '\0';
			return length;
		}
	}
	return GetPrivateProfileStringA(a_section, a_key, a_default, a_buffer, a_size, a_file);
}

unsigned int PresetOverrides::ReadInt(const char* a_section, const char* a_key, int a_default, const char* a_file) const
{
	{
		std::scoped_lock lock(mutex);
		if (const auto* value = sections.empty() || !a_key ? nullptr : Find(a_file, a_section, a_key))
			return static_cast<unsigned int>(std::strtol(value->c_str(), nullptr, 10));
	}
	return GetPrivateProfileIntA(a_section, a_key, a_default, a_file);
}

bool PresetOverrides::Has(const std::filesystem::path& a_file, std::string_view a_section) const
{
	std::scoped_lock lock(mutex);
	return sections.contains(SectionFor(a_file, a_section));
}

void PresetOverrides::CollectKeys(const std::filesystem::path& a_file, std::string_view a_section, std::unordered_set<std::string>& a_keys) const
{
	std::scoped_lock lock(mutex);
	if (const auto entries = sections.find(SectionFor(a_file, a_section)); entries != sections.end())
		for (const auto& [key, value] : entries->second)
			a_keys.insert(key);
}

bool PresetOverrides::WriteString(const char* a_section, const char* a_key, const char* a_value, const char* a_file)
{
	std::scoped_lock lock(mutex);
	const auto section = SectionFor(a_file, a_section);
	const auto key = NormaliseKey(a_key);
	const std::string_view value = a_value;
	if (section.empty() || key.empty() || section.find_first_of("[];\r\n") != std::string::npos ||
		key.find_first_of("=;\r\n") != std::string::npos || key.starts_with('#') || key.starts_with("//") ||
		value.find_first_of(";\r\n") != std::string_view::npos)
		return false;
	sections[section][key] = value;
	dirty = true;
	return true;
}

bool PresetOverrides::Save()
{
	std::scoped_lock lock(mutex);
	if (!dirty)
		return true;
	if (path.empty() || !readable) {
		L->error("[Effects11] Preset overrides not saved: {}", path.empty() ? "the F4SE user folder is unavailable" : "the existing file could not be read");
		return false;
	}

	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	auto temp = path;
	temp += std::format(L".{}.tmp", GetCurrentProcessId());
	std::ofstream out(temp, std::ios::binary | std::ios::trunc);
	for (const auto& [section, entries] : sections) {
		out << '[' << section << "]\r\n";
		for (const auto& [key, value] : entries)
			out << key << '=' << value << "\r\n";
	}
	out.close();
	if (!out || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		L->error("[Effects11] Could not save the preset overrides '{}'", Util::PathHelpers::ToUtf8(path));
		std::filesystem::remove(temp, ec);
		return false;
	}
	dirty = false;
	return true;
}

bool PresetOverrides::ApplyTo(const std::filesystem::path& a_presetRoot) const
{
	std::scoped_lock lock(mutex);
	const auto series = a_presetRoot / PresetManager::kEnbSeriesDirName;
	bool ok = true;
	for (const auto& [section, entries] : sections) {
		auto file = a_presetRoot / PresetManager::kEnbSeriesIniName;
		auto name = section;
		const auto dot = section.find('.');
		const auto weather = std::find_if(weatherSections.begin(), weatherSections.end(), [&](const auto& a_entry) { return a_entry.second == section.substr(0, dot); });
		if (dot != std::string::npos && weather != weatherSections.end()) {
			file = series / std::filesystem::path(weather->first).lexically_relative(FileKey(seriesPath));
			name = section.substr(dot + 1);
		} else if (name.ends_with(".fx")) {
			file = series / (name + ".ini");
		}
		std::transform(name.begin(), name.end(), name.begin(), ::toupper);

		const auto target = file.string();
		std::vector<char> keys(65536);
		const auto length = GetPrivateProfileStringA(name.c_str(), nullptr, "", keys.data(), static_cast<DWORD>(keys.size()), target.c_str());
		std::map<std::string, std::string> authored;
		for (const char* key = keys.data(); key < keys.data() + length && *key; key += strlen(key) + 1)
			authored.try_emplace(NormaliseKey(key), key);
		for (const auto& [key, value] : entries) {
			const auto existing = authored.find(key);
			ok &= WritePrivateProfileStringA(name.c_str(), (existing != authored.end() ? existing->second : key).c_str(), value.c_str(), target.c_str()) != 0;
		}
		WritePrivateProfileStringA(NULL, NULL, NULL, target.c_str());
	}
	return ok;
}

PresetManager& PresetManager::GetSingleton()
{
	static PresetManager instance;
	return instance;
}

std::string PresetManager::FormatPresetIdForLog(const std::string& id)
{
	return id.empty() ? "Legacy" : id;
}

bool PresetManager::UseDataFolder() const
{
	return IsValidEnbSeriesLayout(
		std::filesystem::path("Data") / kEnbSeriesIniName,
		std::filesystem::path("Data") / kEnbSeriesDirName);
}

bool PresetManager::IsValidEnbSeriesLayout(const std::filesystem::path& iniPath, const std::filesystem::path& seriesDir)
{
	return std::filesystem::exists(iniPath) && std::filesystem::is_directory(seriesDir);
}

bool PresetManager::HasLegacyInstall() const
{
	if (UseDataFolder())
		return true;
	return IsValidEnbSeriesLayout(kEnbSeriesIniName, kEnbSeriesDirName);
}

std::filesystem::path PresetManager::GetLegacyENBSeriesPath() const
{
	if (UseDataFolder())
		return std::filesystem::absolute(std::filesystem::path("Data") / kEnbSeriesDirName);
	return std::filesystem::absolute(kEnbSeriesDirName);
}

std::filesystem::path PresetManager::GetLegacyENBSeriesIniPath() const
{
	if (UseDataFolder())
		return std::filesystem::absolute(std::filesystem::path("Data") / kEnbSeriesIniName);
	return std::filesystem::absolute(kEnbSeriesIniName);
}

bool PresetManager::ValidateLibraryPreset(const std::filesystem::path& presetRoot, std::string& outReason)
{
	const auto iniPath = presetRoot / kEnbSeriesIniName;
	const auto seriesPath = presetRoot / kEnbSeriesDirName;

	if (!std::filesystem::exists(iniPath)) {
		outReason = std::format("Missing {}", kEnbSeriesIniName);
		return false;
	}
	if (!std::filesystem::is_directory(seriesPath)) {
		outReason = std::format("Missing {} folder", kEnbSeriesDirName);
		return false;
	}
	if (!std::filesystem::exists(seriesPath / kRequiredEffectFile)) {
		outReason = std::format("Missing required {}", kRequiredEffectFile);
		return false;
	}
	return true;
}

const PresetManager::PresetInfo* PresetManager::FindPreset(const std::string& id) const
{
	for (const auto& preset : presets) {
		if (preset.id == id)
			return &preset;
	}
	return nullptr;
}

void PresetManager::EnsureDefaultSelection()
{
	if (const auto* current = FindPreset(activePresetId); current && current->valid)
		return;
	SelectDefaultPreset();
}

void PresetManager::SelectDefaultPreset()
{
	for (const auto& preset : presets) {
		if (!preset.isLegacy && preset.valid) {
			activePresetId = preset.id;
			return;
		}
	}

	activePresetId = kLegacyPresetId;
}

// FO4: without unified packs every library folder is the preset root and its name is the id.
void PresetManager::ScanLibraryDirectory(const std::filesystem::path& relativePath, std::vector<PresetInfo>& out)
{
	for (const auto& folder : Util::PathHelpers::ListCommunityShaderEntries(relativePath, true)) {
		const auto packName = Util::PathHelpers::ToUtf8(folder.filename());

		PresetInfo info;
		info.id = packName;
		info.displayName = packName;
		info.rootPath = folder;
		info.isLegacy = false;
		info.valid = ValidateLibraryPreset(folder, info.invalidReason);
		out.push_back(std::move(info));
	}
}

void PresetManager::DiscoverPresets()
{
	presets = ScanPresets();
	discovered = true;
	EnsureDefaultSelection();

	L->info("[Effects11] Discovered {} preset(s); active='{}'",
		presets.size(), FormatPresetIdForLog(activePresetId));
}

// FO4: only Legacy and the Effects11 library are scanned; F4CS has no unified preset library.
std::vector<PresetManager::PresetInfo> PresetManager::ScanPresets() const
{
	Util::FileHelpers::EnsureDirectoryExists(Util::PathHelpers::GetEffects11PresetsRealPath());
	std::vector<PresetInfo> found;

	PresetInfo legacy;
	legacy.id = kLegacyPresetId;
	legacy.displayName = "Legacy (game root / Data)";
	legacy.isLegacy = true;
	legacy.valid = HasLegacyInstall();
	if (!legacy.valid)
		legacy.invalidReason = std::format("No {} + {} folder at game root or Data", kEnbSeriesIniName, kEnbSeriesDirName);
	else
		legacy.rootPath = GetLegacyENBSeriesIniPath().parent_path();
	found.push_back(std::move(legacy));

	ScanLibraryDirectory(Util::PathHelpers::kEffects11PresetsSubdir, found);

	// Keep Legacy first; sort library entries by display name.
	std::sort(found.begin() + 1, found.end(), [](const PresetInfo& a, const PresetInfo& b) {
		return a.displayName < b.displayName;
	});
	return found;
}

std::filesystem::path PresetManager::GetActiveLibraryRoot() const
{
	if (IsLegacyActive())
		return {};

	if (const auto* preset = FindPreset(activePresetId); preset && preset->valid && !preset->isLegacy)
		return preset->rootPath;

	return {};
}

std::filesystem::path PresetManager::GetENBSeriesPath() const
{
	if (const auto libraryRoot = GetActiveLibraryRoot(); !libraryRoot.empty())
		return std::filesystem::absolute(libraryRoot / kEnbSeriesDirName);
	return GetLegacyENBSeriesPath();
}

std::filesystem::path PresetManager::GetENBSeriesIniPath() const
{
	if (const auto libraryRoot = GetActiveLibraryRoot(); !libraryRoot.empty())
		return std::filesystem::absolute(libraryRoot / kEnbSeriesIniName);
	return GetLegacyENBSeriesIniPath();
}

std::filesystem::path PresetManager::GetOverridesFolder() const
{
	const auto user = cs::util::F4SEUserDirectory();
	if (user.empty())
		return {};
	const auto root = user / "FO4CommunityShaders" / "Effects11" / "Overrides";
	if (const auto libraryRoot = GetActiveLibraryRoot(); !libraryRoot.empty())
		return root / "Effects11" / libraryRoot.filename();
	return root / (UseDataFolder() ? "Data" : "Game");
}

void PresetManager::LoadOverrides()
{
	auto file = GetOverridesFolder();
	if (!file.empty())
		file += ".ini";
	overrides.Load(file, GetENBSeriesPath());
}

bool PresetManager::SetActivePreset(const std::string& id)
{
	if (!discovered)
		DiscoverPresets();

	const auto* preset = FindPreset(id);
	if (!preset) {
		L->warn("[Effects11] Unknown preset id '{}'", FormatPresetIdForLog(id));
		return false;
	}
	if (!preset->valid) {
		L->warn("[Effects11] Cannot activate invalid preset '{}': {}", preset->displayName, preset->invalidReason);
		return false;
	}

	activePresetId = id;
	L->info("[Effects11] Active preset set to '{}'", FormatPresetIdForLog(id));
	return true;
}

void PresetManager::ReloadActive()
{
	// SettingManager::Load() reinitializes WeatherManager via ReloadAllWeatherSettings().
	// EffectManager::Apply() unloads/recompiles ENB FX only, not the CS shader cache.
	SettingManager::GetSingleton().Load();
	EffectManager::GetSingleton().Apply();
}

bool PresetManager::SwitchPreset(const std::string& id, bool saveCurrent)
{
	if (!discovered)
		DiscoverPresets();

	if (id == activePresetId) {
		if (const auto* current = FindPreset(activePresetId); current && current->valid)
			return true;
	}

	const auto* target = FindPreset(id);
	if (!target || !target->valid)
		return false;

	if (saveCurrent) {
		// Switching reloads from disk, so a failed write would lose its edits
		if (const auto* current = FindPreset(activePresetId); current && current->valid && !Overlays::Manager::GetSingleton().SavePreset()) {
			L->error("[Effects11] Preset switch stopped: the preset or an overlay could not be saved");
			return false;
		}
	}

	if (!SetActivePreset(id))
		return false;

	ReloadActive();
	return true;
}

std::filesystem::path PresetManager::GetActivePresetRoot() const
{
	return GetENBSeriesIniPath().parent_path();
}

bool PresetManager::CanExportActivePreset() const
{
	std::string reason;
	return ValidateLibraryPreset(GetActivePresetRoot(), reason);
}

bool PresetManager::ExportActivePresetTo(const std::filesystem::path& destRoot, bool saveCurrent)
{
	if (destRoot.empty()) {
		L->error("[Effects11] Export failed: destination root is empty");
		return false;
	}

	if (!discovered)
		DiscoverPresets();

	const auto* current = FindPreset(activePresetId);
	if (!current || !current->valid) {
		L->error("[Effects11] Export failed: active preset '{}' is missing or invalid",
			FormatPresetIdForLog(activePresetId));
		return false;
	}

	if (saveCurrent && !Overlays::Manager::GetSingleton().SavePreset()) {
		L->error("[Effects11] Export failed: the preset or an overlay could not be saved");
		return false;
	}

	const auto sourceRoot = GetActivePresetRoot();
	std::string sourceReason;
	if (!ValidateLibraryPreset(sourceRoot, sourceReason)) {
		L->error("[Effects11] Export failed: active preset root '{}' is invalid ({})",
			Util::PathHelpers::ToUtf8(sourceRoot), sourceReason);
		return false;
	}

	std::error_code ec;
	if (std::filesystem::equivalent(sourceRoot, destRoot, ec)) {
		L->info("[Effects11] Export skipped copy; '{}' is already the active preset root", Util::PathHelpers::ToUtf8(destRoot));
		return true;
	}

	const auto srcIni = sourceRoot / kEnbSeriesIniName;
	const auto srcSeries = sourceRoot / kEnbSeriesDirName;
	const auto destIni = destRoot / kEnbSeriesIniName;
	const auto destSeries = destRoot / kEnbSeriesDirName;

	// FO4: the destination may hold a preset as its author shipped it, so an existing one is refused where Skyrim replaced it.
	if (std::filesystem::exists(destIni, ec) || std::filesystem::exists(destSeries, ec)) {
		L->error("[Effects11] Export failed: '{}' already holds a preset", Util::PathHelpers::ToUtf8(destRoot));
		return false;
	}

	Util::FileHelpers::EnsureDirectoryExists(destRoot);

	std::filesystem::copy_file(srcIni, destIni, std::filesystem::copy_options::overwrite_existing, ec);
	if (ec) {
		L->error("[Effects11] Export failed copying '{}': {}", Util::PathHelpers::ToUtf8(srcIni), ec.message());
		return false;
	}

	std::filesystem::copy(srcSeries, destSeries,
		std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
	if (ec) {
		L->error("[Effects11] Export failed copying '{}': {}", Util::PathHelpers::ToUtf8(srcSeries), ec.message());
		return false;
	}

	// Optional companion file some ENB packs ship next to enbseries.ini.
	const auto srcLocal = sourceRoot / "enblocal.ini";
	if (std::filesystem::is_regular_file(srcLocal, ec)) {
		std::filesystem::copy_file(srcLocal, destRoot / "enblocal.ini",
			std::filesystem::copy_options::overwrite_existing, ec);
		if (ec)
			L->warn("[Effects11] Export could not copy enblocal.ini: {}", ec.message());
	}

	// FO4: the user's saved edits and overlay files live outside the preset, so the copy takes them here.
	if (const auto userFiles = GetOverridesFolder(); std::filesystem::is_directory(userFiles, ec))
		std::filesystem::copy(userFiles, destSeries,
			std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
	else
		ec.clear();
	if (ec || !overrides.ApplyTo(destRoot)) {
		L->error("[Effects11] Export failed writing the saved edits into '{}'", Util::PathHelpers::ToUtf8(destRoot));
		return false;
	}

	std::string destReason;
	if (!ValidateLibraryPreset(destRoot, destReason)) {
		L->error("[Effects11] Export wrote an invalid layout at '{}': {}", Util::PathHelpers::ToUtf8(destRoot), destReason);
		return false;
	}

	L->info("[Effects11] Exported active preset '{}' to '{}'",
		FormatPresetIdForLog(activePresetId), Util::PathHelpers::ToUtf8(destRoot));
	return true;
}
