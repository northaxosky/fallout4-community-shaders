#include "PresetManager.h"

#include "EffectManager.h"
#include "Overlays/OverlayFiles.h"
#include "Overlays/PresetOverlays.h"
#include "SceneHandoff.h"
#include "SettingManager.h"
#include "Utils/F4SEUserDirectory.h"
#include "Utils/FileSystem.h"
#include "Utils/Format.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <stdexcept>

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");
	constexpr auto kSceneSection = "scenecontrol";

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

bool PresetOverrides::ReadSections(SectionTable& a_sections) const
{
	std::error_code ec;
	std::ifstream file(path);
	if (!file)
		return !std::filesystem::exists(path, ec) && !ec;
	std::string section;
	for (std::string line; std::getline(file, line);) {
		if (line.starts_with("\xEF\xBB\xBF"))
			line.erase(0, 3);
		PresetIni::StripComment(line);
		line = Trim(line.substr(0, line.find(';')));
		if (line.empty() || line.starts_with('#'))
			continue;
		if (line.front() == '[' && line.back() == ']') {
			section = Util::ToLower(Trim(line.substr(1, line.size() - 2)));
		} else if (const auto pos = line.find('='); pos != std::string::npos) {
			auto value = Trim(line.substr(pos + 1));
			if (value.size() > 1 && (value.front() == '"' || value.front() == '\'') && value.front() == value.back())
				value = Trim(value.substr(1, value.size() - 2));
			a_sections[section][NormaliseKey(line.substr(0, pos))] = std::move(value);
		}
	}
	return !file.bad();
}

void PresetOverrides::Load(const std::filesystem::path& a_path, const std::filesystem::path& a_seriesPath)
{
	std::scoped_lock lock(mutex);
	path = a_path;
	seriesPath = a_seriesPath;
	sections.clear();
	weatherSections.clear();
	readable = ReadSections(sections);
	if (!readable) {
		sections.clear();
		L->error("[Effects11] Could not read the preset overrides '{}'; they are left untouched and nothing is saved over them", Util::PathHelpers::ToUtf8(path));
	}

	const PresetIni list(PresetManager::GetSingleton().ResolvePresetFile(seriesPath / "_weatherlist.ini"));
	for (const auto& name : list.GetSectionNames()) {
		const auto* fileName = list.Find(name, "FileName");
		const auto* weatherIDs = list.Find(name, "WeatherIDs");
		if (_strnicmp(name.c_str(), "WEATHER", 7) == 0 && fileName && !fileName->empty() && weatherIDs && !weatherIDs->empty())
			weatherSections.try_emplace(FileKey(PresetManager::GetSingleton().ResolvePresetFile(seriesPath / *fileName)), Util::ToLower(name));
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

unsigned long PresetOverrides::ReadString(const char* a_section, const char* a_key, const char* a_default, char* a_buffer, unsigned long a_size, const PresetIni& a_file) const
{
	std::scoped_lock lock(mutex);
	const auto* value = sections.empty() ? nullptr : Find(a_file.GetPath(), a_section, a_key);
	if (!value)
		value = a_file.Find(a_section, a_key);
	const std::string_view text = value ? std::string_view(*value) : a_default;
	const auto length = static_cast<unsigned long>(text.copy(a_buffer, a_size - 1));
	a_buffer[length] = '\0';
	return length;
}

unsigned int PresetOverrides::ReadInt(const char* a_section, const char* a_key, int a_default, const PresetIni& a_file) const
{
	std::scoped_lock lock(mutex);
	const auto* value = sections.empty() ? nullptr : Find(a_file.GetPath(), a_section, a_key);
	if (!value)
		value = a_file.Find(a_section, a_key);
	// An empty value gives the default, as GetPrivateProfileInt does
	return static_cast<unsigned int>(value && !value->empty() ? std::strtol(value->c_str(), nullptr, 10) : a_default);
}

bool PresetOverrides::HasWeather(const std::filesystem::path& a_file) const
{
	std::scoped_lock lock(mutex);
	const auto weather = weatherSections.find(FileKey(a_file));
	return weather != weatherSections.end() &&
	       std::ranges::any_of(sections, [&](const auto& a_entry) { return a_entry.first.starts_with(weather->second + "."); });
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
			a_keys.insert(Effect::NormalizeIniKey(key));
}

void PresetOverrides::Swap(PresetOverrides& a_other)
{
	std::scoped_lock lock(mutex, a_other.mutex);
	path.swap(a_other.path);
	seriesPath.swap(a_other.seriesPath);
	sections.swap(a_other.sections);
	weatherSections.swap(a_other.weatherSections);
	std::swap(readable, a_other.readable);
}

std::optional<bool> PresetOverrides::GetSceneControl(E11Handoff::Feature a_feature) const
{
	std::scoped_lock lock(mutex);
	const auto section = sections.find(kSceneSection);
	if (section == sections.end() || a_feature >= E11Handoff::Feature::Count)
		return std::nullopt;
	const auto entry = section->second.find(Util::ToLower(std::string(E11Handoff::GetShortName(a_feature))));
	if (entry == section->second.end())
		return std::nullopt;
	if (entry->second == "1" || Util::IEquals(entry->second, "true"))
		return true;
	if (entry->second == "0" || Util::IEquals(entry->second, "false"))
		return false;
	return std::nullopt;
}

bool PresetOverrides::WriteSceneControl(E11Handoff::Feature a_feature, std::optional<bool> a_value)
{
	std::scoped_lock lock(mutex);
	if (a_feature >= E11Handoff::Feature::Count || !readable || path.empty())
		return false;

	// Refuse to replace a file changed outside the editor since the preset was loaded.
	SectionTable updated;
	if (!ReadSections(updated) || updated != sections)
		return false;
	const auto key = Util::ToLower(std::string(E11Handoff::GetShortName(a_feature)));
	if (a_value) {
		updated[kSceneSection][key] = *a_value ? "true" : "false";
	} else if (const auto section = updated.find(kSceneSection); section != updated.end()) {
		section->second.erase(key);
		if (section->second.empty())
			updated.erase(section);
	}
	if (!WriteSections(updated))
		return false;
	sections.swap(updated);
	return true;
}

bool PresetOverrides::Save(const std::filesystem::path& a_file, const std::vector<PresetEdit>& a_edits)
{
	if (a_edits.empty())
		return true;

	std::scoped_lock lock(mutex);
	auto updated = sections;
	for (const auto& edit : a_edits) {
		const auto section = SectionFor(a_file, edit.section);
		const auto key = NormaliseKey(edit.key);
		if (section.empty() || key.empty() || section.find_first_of("[];\r\n") != std::string::npos ||
			key.find_first_of("=;\r\n") != std::string::npos || key.starts_with('#') || key.starts_with("//") ||
			edit.value.find_first_of(";\r\n") != std::string::npos) {
			L->warn("[Effects11] Invalid override [{}] {} in '{}'", section, key, Util::PathHelpers::ToUtf8(a_file));
			return false;
		}
		updated[section][key] = edit.value;
	}
	if (!WriteSections(updated))
		return false;
	sections.swap(updated);
	return true;
}

bool PresetOverrides::WriteSections(const SectionTable& a_sections) const
{
	if (path.empty() || !readable) {
		L->error("[Effects11] Preset overrides not saved: {}", path.empty() ? "the F4SE user folder is unavailable" : "the existing file could not be read");
		return false;
	}

	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	auto temp = path;
	temp += std::format(L".{}.tmp", GetCurrentProcessId());
	std::ofstream out(temp, std::ios::binary | std::ios::trunc);
	for (const auto& [section, entries] : a_sections) {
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
	return true;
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

	if (!std::filesystem::is_regular_file(iniPath)) {
		outReason = std::format("Missing {}", kEnbSeriesIniName);
		return false;
	}
	if (!std::filesystem::is_directory(seriesPath)) {
		outReason = std::format("Missing {} folder", kEnbSeriesDirName);
		return false;
	}
	if (!std::filesystem::is_regular_file(seriesPath / kRequiredEffectFile) && !std::filesystem::is_regular_file(presetRoot / kRequiredEffectFile)) {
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

std::string PresetManager::GetDefaultPresetId() const
{
	const auto it = std::ranges::find_if(presets, &PresetInfo::valid);
	return it != presets.end() ? it->id : kLegacyPresetId;
}

// FO4: the feature selector reads only the Effects11 backend of Skyrim's unified packs.
std::filesystem::path PresetManager::ResolveEffects11Root(const std::filesystem::path& packRoot, PresetInfo& info)
{
	auto manifestName = packRoot.filename();
	manifestName += ".json";
	if (!std::filesystem::exists(packRoot / manifestName))
		manifestName = "preset.json";
	const auto manifestPath = ResolveAssetPath(packRoot, manifestName);
	if (manifestPath.empty())
		return {};

	std::filesystem::path preferredRoot;
	if (const auto manifest = Util::FileHelpers::ReadJsonFile(manifestPath, "preset pack manifest"); manifest && manifest->is_object()) {
		if (const auto backends = manifest->find("backends"); backends != manifest->end() && backends->is_object()) {
			if (const auto enabled = backends->find("effects11"); enabled != backends->end() && enabled->is_boolean() && !enabled->get<bool>())
				return {};
		}
		if (const auto name = manifest->find("name"); name != manifest->end() && name->is_string() && !name->get_ref<const std::string&>().empty())
			info.displayName = name->get<std::string>();
		if (const auto control = manifest->find("sceneControl"); control != manifest->end() && control->is_object())
			info.sceneControl = *control;
		if (const auto effects = manifest->find("effects11"); effects != manifest->end() && effects->is_object()) {
			if (const auto path = effects->find("path"); path != effects->end() && path->is_string()) {
				const auto& text = path->get_ref<const std::string&>();
				if (!text.contains('\0') && !text.contains(':'))
					preferredRoot = ResolveAssetPath(packRoot, Util::PathHelpers::FromUtf8(text));
			}
		}
	}

	// Classic ENB drops put enbseries at the pack root instead of effects11/.
	for (const auto& root : { preferredRoot, ResolveAssetPath(packRoot, "effects11"), packRoot }) {
		std::string reason;
		if (root.empty() || !ValidateLibraryPreset(root, reason))
			continue;
		// FO4: keep the manifest, backend and its entry files under the pack even through links.
		const auto series = ResolveAssetPath(root, kEnbSeriesDirName);
		if (series.empty() || ResolveAssetPath(root, kEnbSeriesIniName).empty())
			continue;
		const auto& shaders = std::filesystem::is_regular_file(series / kRequiredEffectFile) ? series : root;
		if (!ResolveAssetPath(shaders, kRequiredEffectFile).empty())
			return root;
	}
	return {};
}

void PresetManager::ScanLibraryDirectory(const std::filesystem::path& relativePath, bool unifiedPacks, std::vector<PresetInfo>& out)
{
	for (const auto& folder : Util::PathHelpers::ListCommunityShaderEntries(relativePath, true)) {
		const auto packName = Util::PathHelpers::ToUtf8(folder.filename());
		PresetInfo info;
		info.id = unifiedPacks ? std::string(kUnifiedPackIdPrefix) + packName : packName;
		info.displayName = packName;
		info.isUnifiedPack = unifiedPacks;
		try {
			if (unifiedPacks) {
				if (ResolveAssetPath(folder.parent_path(), folder.filename()).empty())
					continue;
				info.rootPath = ResolveEffects11Root(folder, info);
				if (info.rootPath.empty())
					continue;
				info.packBase = std::filesystem::weakly_canonical(info.rootPath);
			} else {
				info.rootPath = folder;
				info.valid = ValidateLibraryPreset(folder, info.invalidReason);
			}
		} catch (const std::filesystem::filesystem_error& error) {
			L->warn("[Effects11] Could not inspect preset '{}': {}", packName, error.what());
			continue;
		}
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

	ScanLibraryDirectory(Util::PathHelpers::kEffects11PresetsSubdir, false, found);
	ScanLibraryDirectory("Presets", true, found);

	// FO4: one selector lists both libraries. Distinguish packs with the same display name.
	std::map<std::string, size_t> names;
	for (const auto& preset : found)
		++names[Util::ToLower(preset.displayName)];
	for (auto& preset : found)
		if (preset.isUnifiedPack && names[Util::ToLower(preset.displayName)] > 1)
			preset.displayName += std::format(" ({})", preset.id);

	// Keep Legacy first and sort the other entries by display name.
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

std::filesystem::path PresetManager::GetEffectDirectory() const
{
	// FO4: older presets keep all FX beside enbseries.ini. The primary shader selects one directory for every stage.
	const auto series = GetENBSeriesPath();
	const auto root = series.parent_path();
	if (!std::filesystem::is_regular_file(series / kRequiredEffectFile) &&
		std::filesystem::is_regular_file(root / kRequiredEffectFile) && IsValidEnbSeriesLayout(root / kEnbSeriesIniName, series))
		return root;
	return series;
}

std::filesystem::path PresetManager::ResolveAssetPath(const std::filesystem::path& directory, const std::filesystem::path& name)
{
	const auto relative = name.lexically_normal();
	if (relative.empty() || relative.has_root_path() || *relative.begin() == "..")
		return {};

	// FO4: texture annotations and exists pragmas stay inside the same directory as shader includes, even through links.
	const auto base = std::filesystem::weakly_canonical(directory);
	const auto file = std::filesystem::weakly_canonical(directory / relative);
	if (std::mismatch(base.begin(), base.end(), file.begin(), file.end()).first != base.end())
		return {};
	return directory / relative;
}

std::filesystem::path PresetManager::ResolvePresetFile(const std::filesystem::path& path) const
{
	if (!activePresetId.starts_with(kUnifiedPackIdPrefix))
		return path;

	// FO4: a link under the pack or the backend directory itself can change between discovery and load.
	const auto* preset = FindPreset(activePresetId);
	if (preset && preset->isUnifiedPack && std::filesystem::weakly_canonical(preset->rootPath) == preset->packBase) {
		const auto relative = path.lexically_relative(preset->rootPath);
		if (!relative.native().contains(L':') && !relative.native().contains(L'\0')) {
			if (auto file = ResolveAssetPath(preset->rootPath, relative); !file.empty())
				return file;
		}
	}
	throw std::runtime_error(std::format("Preset '{}' rejected a path outside its pack: {}", activePresetId, Util::PathHelpers::ToUtf8(path)));
}

std::filesystem::path PresetManager::GetSeriesFile(const std::filesystem::path& name) const
{
	return ResolvePresetFile(GetENBSeriesPath() / name);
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
	if (const auto libraryRoot = GetActiveLibraryRoot(); !libraryRoot.empty()) {
		// FO4: the override belongs to the pack, even when several packs use an effects11/ subfolder.
		if (activePresetId.starts_with(kUnifiedPackIdPrefix))
			return root / "Presets" / Util::PathHelpers::FromUtf8(std::string_view(activePresetId).substr(kUnifiedPackIdPrefix.size()));
		return root / "Effects11" / libraryRoot.filename();
	}
	return root / (UseDataFolder() ? "Data" : "Game");
}

void PresetManager::LoadOverrides()
{
	// FO4: the settings and overlay readers open the author's files afterwards. Check their paths on every load.
	if (activePresetId.starts_with(kUnifiedPackIdPrefix)) {
		ResolvePresetFile(GetENBSeriesIniPath());
		GetSeriesFile(Overlays::kListFileName);
		const auto folder = GetSeriesFile(Overlays::kFolderName);
		if (std::filesystem::is_directory(folder)) {
			for (const auto& entry : std::filesystem::directory_iterator(folder))
				if (Util::IEquals(Util::PathHelpers::ToUtf8(entry.path().extension()), ".ini"))
					ResolvePresetFile(entry.path());
		}
	}
	auto file = GetOverridesFolder();
	if (!file.empty())
		file += ".ini";
	overrides.Load(file, GetENBSeriesPath());
}

bool PresetManager::IsUnifiedPackActive() const
{
	return !loadedPackId.empty() && loadedPackId == activePresetId && EffectManager::GetSingleton().IsPresetLoaded();
}

void PresetManager::LoadSceneControl()
{
	sceneControlError.reset();
	auto control = nlohmann::json::object();
	if (const auto* pack = FindPreset(activePresetId); pack && pack->isUnifiedPack && loadedPackId == pack->id) {
		if (pack->sceneControl.is_object())
			control = pack->sceneControl;
		for (size_t i = 0; i < static_cast<size_t>(E11Handoff::Feature::Count); ++i) {
			const auto feature = static_cast<E11Handoff::Feature>(i);
			if (const auto choice = overrides.GetSceneControl(feature))
				control[std::string(E11Handoff::GetShortName(feature))] = *choice;
		}
	}
	E11Handoff::ApplyManifest(control);
}

bool PresetManager::SetSceneControl(E11Handoff::Feature feature, std::optional<bool> handedOff)
{
	if (!IsUnifiedPackActive() || feature >= E11Handoff::Feature::Count)
		return false;
	if (!overrides.WriteSceneControl(feature, handedOff)) {
		sceneControlError = feature;
		L->warn("[Effects11] Could not save the scene control for '{}' in '{}'", E11Handoff::GetShortName(feature), activePresetId);
		return false;
	}
	LoadSceneControl();
	return true;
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

bool PresetManager::LoadActive(bool keepCurrent)
{
	// SettingManager::Load() reinitializes WeatherManager via ReloadAllWeatherSettings().
	// EffectManager::Apply() unloads/recompiles ENB FX only, not the CS shader cache.
	switchError.clear();
	auto& effects = EffectManager::GetSingleton();
	const auto load = [&] {
		SettingManager::GetSingleton().Load();
		effects.Apply();
	};
	const auto series = GetENBSeriesPath();
	if (effects.IsPresetLoaded() && !loadedSeries.empty() && (keepCurrent || loadedSeries == series)) {
		if (!effects.Reload(load, switchError))
			return false;
	} else {
		loadedSeries.clear();
		loadedPackId.clear();
		if (!effects.RunLoad(load)) {
			LoadSceneControl();
			return false;
		}
	}

	// The scene belongs to the chain that compiled. A rejected replacement keeps the previous handoff.
	loadedSeries = series;
	loadedPackId = activePresetId.starts_with(kUnifiedPackIdPrefix) ? activePresetId : std::string{};
	LoadSceneControl();
	return true;
}

bool PresetManager::RevertActive()
{
	switchError.clear();
	// Check the library INI before detaching any overrides or resetting controls.
	std::ifstream source(GetENBSeriesIniPath());
	if (!source && !IsLegacyActive()) {
		switchError = std::format("Could not read {} for preset '{}'.", kEnbSeriesIniName, FormatPresetIdForLog(activePresetId));
		return false;
	}
	auto& effects = EffectManager::GetSingleton();
	if (!effects.RunLoad([&] {
			SettingManager::GetSingleton().Load();
			// An omitted key must lose any edit made since the last load.
			for (auto* effect : effects.AllEffects())
				effect->RestoreDefaultValues();
			effects.Load();
		}))
		return false;
	LoadSceneControl();
	return true;
}

bool PresetManager::SwitchPreset(const std::string& id, bool saveCurrent)
{
	if (!discovered)
		DiscoverPresets();
	switchError.clear();

	const auto* target = FindPreset(id);
	if (!target || !target->valid) {
		switchError = std::format("Preset '{}' is not available{}", FormatPresetIdForLog(id), target ? ": " + target->invalidReason : ".");
		L->warn("[Effects11] {}", switchError);
		return false;
	}

	// A preset can disappear between discovery and selection. Keep the live chain
	// and any unsaved edits until the selected file has been checked.
	std::ifstream source;
	if (!target->isLegacy)
		source.open(target->rootPath / kEnbSeriesIniName);
	if (!target->isLegacy && !source) {
		switchError = std::format("Could not read {} for preset '{}'.", kEnbSeriesIniName, FormatPresetIdForLog(id));
		return false;
	}
	if (id == activePresetId)
		return true;

	auto& effectManager = EffectManager::GetSingleton();
	if (saveCurrent && effectManager.HasPresetValues()) {
		// Switching reloads from disk, so a failed write would lose its edits
		if (const auto* current = FindPreset(activePresetId); current && current->valid && !Overlays::Manager::GetSingleton().SavePreset()) {
			switchError = "The preset or an overlay could not be saved, so the preset was not switched.";
			L->error("[Effects11] Preset switch stopped: the preset or an overlay could not be saved");
			return false;
		}
	}

	const std::string previousId = activePresetId;
	const bool previousLoaded = effectManager.IsPresetLoaded();
	if (!SetActivePreset(id))
		return false;

	if (ReloadActive())
		return true;
	if (!previousLoaded) {
		switchError = std::format("Preset '{}' could not be loaded. {}", FormatPresetIdForLog(id), effectManager.GetFailure());
		return false;
	}

	const std::string failure = effectManager.GetFailure();
	const bool restored = SetActivePreset(previousId) && ReloadActive();
	switchError = std::format("Preset '{}' could not be loaded, {} '{}' {}. {}", FormatPresetIdForLog(id), restored ? "so" : "and",
		FormatPresetIdForLog(previousId), restored ? "was kept" : "could not be loaded again", failure);
	L->error("[Effects11] {}", switchError);
	return false;
}

bool PresetManager::Rescan()
{
	switchError.clear();
	auto found = ScanPresets();
	const auto active = std::ranges::find(found, activePresetId, &PresetInfo::id);
	const auto* previous = FindPreset(activePresetId);
	auto& effects = EffectManager::GetSingleton();
	const bool foundActive = active != found.end() && active->valid;
	const bool redirected = foundActive && previous && previous->isUnifiedPack &&
	                        (previous->rootPath != active->rootPath || previous->packBase != active->packBase);
	if (foundActive && !redirected && effects.HasPresetValues()) {
		// A pack can change ownership without changing its shaders. Keep unsaved edits and histories.
		presets = std::move(found);
		LoadSceneControl();
		discovered = true;
		return false;
	}
	if (effects.HasPresetValues() && !Overlays::Manager::GetSingleton().SavePreset()) {
		switchError = "The active preset could not be saved, so the preset list was not updated.";
		L->error("[Effects11] {}", switchError);
		return false;
	}

	const auto previousId = activePresetId;
	const bool keepCurrent = effects.IsPresetLoaded();
	presets.swap(found);
	discovered = true;
	if (foundActive) {
		// A failed redirect must not silently select a different pack.
		if (LoadActive(keepCurrent))
			return true;
	} else {
		// Match SelectDefaultPreset's order. A valid folder may still have a broken shader.
		const auto tryPreset = [&](const PresetInfo& preset) {
			if (!preset.valid)
				return false;
			activePresetId = preset.id;
			if (LoadActive(keepCurrent))
				return true;
			L->warn("[Effects11] Could not load replacement preset '{}'", FormatPresetIdForLog(preset.id));
			return false;
		};
		for (size_t i = 1; i < presets.size(); ++i)
			if (tryPreset(presets[i]))
				return true;
		if (tryPreset(presets.front()))
			return true;
	}

	activePresetId = previousId;
	if (keepCurrent) {
		presets.swap(found);
		if (switchError.empty())
			switchError = "No other preset could be loaded. The previous shaders are still active.";
	} else {
		EnsureDefaultSelection();
		switchError = std::format("No preset could be loaded. {}", effects.GetFailure());
	}
	L->warn("[Effects11] {}", switchError);
	return false;
}

std::filesystem::path PresetManager::GetActivePresetRoot() const
{
	return GetENBSeriesIniPath().parent_path();
}
