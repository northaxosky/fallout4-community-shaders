#include "WeatherManager.h"

#include "EffectManager.h"
#include "PresetManager.h"
#include "SettingManager.h"
#include "Utils/FileSystem.h"
#include "Utils/Format.h"
#include <Windows.h>
#include <charconv>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");
}

WeatherManager& WeatherManager::GetSingleton()
{
	static WeatherManager instance;
	return instance;
}

void WeatherManager::Initialize()
{
	LoadWeatherList();
	LoadLocationWeather();
}

void WeatherManager::LoadWeatherList()
{
	std::filesystem::path weatherListPath = PresetManager::GetSingleton().GetENBSeriesPath() / "_weatherlist.ini";
	weatherEntries.clear();
	weatherIDMap.clear();

	if (!std::filesystem::exists(weatherListPath)) {
		L->warn("[WeatherManager] _weatherlist.ini not found at {}", Util::PathHelpers::ToUtf8(weatherListPath));
		return;
	}

	const PresetIni weatherList(weatherListPath);
	auto sectionNames = weatherList.GetSectionNames();
	if (sectionNames.empty()) {
		L->error("[WeatherManager] Failed to read sections from _weatherlist.ini");
		return;
	}

	// FO4: ENB keeps the first weather group that lists an ID and matches section names without case. The sections are taken in
	// name order, so the group kept does not depend on where the file puts it, and a group number counts only up to
	// 16777215, the largest the shaders receive exactly.
	std::ranges::sort(sectionNames, {}, [](const std::string& name) { return Util::ToLower(name); });
	for (const std::string& sectionName : sectionNames) {
		// Skip non-weather sections
		if (_strnicmp(sectionName.c_str(), "WEATHER", 7) != 0) {
			continue;
		}

		uint32_t group = 0;
		const char* sectionEnd = sectionName.data() + sectionName.size();
		if (const auto parsed = std::from_chars(sectionName.data() + 7, sectionEnd, group); parsed.ec != std::errc() || parsed.ptr != sectionEnd || group > 0xFFFFFF) {
			continue;
		}

		// Get filename
		const auto* fileName = weatherList.Find(sectionName, "FileName");
		// FO4: a weather file stays inside the preset folder.
		const auto relativeName = std::filesystem::path(fileName ? *fileName : std::string()).lexically_normal();
		if (relativeName.empty() || relativeName.has_root_path() || *relativeName.begin() == "..") {
			continue;  // Skip empty weather entries
		}

		// Get weather IDs
		const auto* weatherIDs = weatherList.Find(sectionName, "WeatherIDs");
		if (!weatherIDs || weatherIDs->empty())
			continue;

		WeatherEntry entry;
		entry.fileName = *fileName;
		ParseWeatherIDs(*weatherIDs, entry.weatherIDs);
		std::erase_if(entry.weatherIDs, [&](uint32_t weatherID) { return weatherIDMap.contains(weatherID); });

		// Load the weather file through SettingManager once for all associated IDs
		SettingManager::GetSingleton().LoadWeatherSettings(entry.weatherIDs, PresetManager::GetSingleton().GetENBSeriesPath() / entry.fileName);

		weatherEntries[sectionName] = std::move(entry);
		for (uint32_t weatherID : weatherEntries[sectionName].weatherIDs) {
			weatherIDMap[weatherID] = sectionName;
		}
	}
}

WeatherManager::WeatherEntry* WeatherManager::FindWeatherEntry(uint32_t weatherID)
{
	auto it = weatherIDMap.find(weatherID);
	if (it != weatherIDMap.end()) {
		auto entryIt = weatherEntries.find(it->second);
		if (entryIt != weatherEntries.end()) {
			return &entryIt->second;
		}
	}
	return nullptr;
}

void WeatherManager::ParseWeatherIDs(const std::string& weatherIDsStr, std::vector<uint32_t>& weatherIDs)
{
	weatherIDs.clear();

	std::stringstream ss(weatherIDsStr);
	std::string token;

	while (std::getline(ss, token, ',')) {
		// Trim whitespace
		token.erase(0, token.find_first_not_of(" \t"));
		token.erase(token.find_last_not_of(" \t") + 1);

		if (!token.empty()) {
			try {
				uint32_t weatherID = ParseHexID(token);
				if (weatherID != 0) {
					weatherIDs.push_back(weatherID);
				}
			} catch (const std::exception& e) {
				L->warn("[WeatherManager] Failed to parse weather ID '{}': {}", token, e.what());
			}
		}
	}
}

uint32_t WeatherManager::ParseHexID(const std::string& hexStr)
{
	constexpr auto whitespace = " \t\r\n\f\v";
	const auto first = hexStr.find_first_not_of(whitespace);
	if (first == std::string::npos)
		return 0;

	std::string_view token(hexStr.data() + first, hexStr.find_last_not_of(whitespace) - first + 1);
	if (token.starts_with("0x") || token.starts_with("0X"))
		token.remove_prefix(2);

	uint32_t id = 0;
	const auto end = token.data() + token.size();
	const auto result = std::from_chars(token.data(), end, id, 16);
	if (result.ec != std::errc() || result.ptr != end)
		throw std::invalid_argument("Invalid hexadecimal form ID");

	return PresetFormID(id);
}

void WeatherManager::LoadLocationWeather()
{
	std::filesystem::path locationWeatherPath = PresetManager::GetSingleton().GetENBSeriesPath() / "_locationweather.ini";
	locationWeatherMap.clear();

	if (!std::filesystem::exists(locationWeatherPath)) {
		L->info("[WeatherManager] _locationweather.ini not found, location weather disabled");
		return;
	}

	const PresetIni locationWeather(locationWeatherPath);
	for (const std::string& sectionName : locationWeather.GetSectionNames()) {
		uint32_t worldSpaceID = 0;
		try {
			worldSpaceID = ParseHexID(sectionName);
		} catch (...) {
			continue;
		}

		for (const auto& [locationStr, weatherStr] : locationWeather.GetEntries(sectionName)) {
			try {
				uint32_t locationID = ParseHexID(locationStr);
				uint32_t fakeWeatherID = ParseHexID(weatherStr);
				if (locationID != 0 && fakeWeatherID != 0) {
					locationWeatherMap[worldSpaceID][locationID] = fakeWeatherID;
				}
			} catch (...) {
				continue;
			}
		}
	}

	L->info("[WeatherManager] Loaded location weather for {} worldspaces", locationWeatherMap.size());
}

uint32_t WeatherManager::GetEffectiveWeatherID(uint32_t actualWeatherID)
{
	auto& effectManager = EffectManager::GetSingleton();
	if (!SettingManager::GetSingleton().GetValue<bool>(effectManager.ids.enableLocationWeather)) {
		return actualWeatherID;
	}

	if (locationWeatherMap.empty()) {
		return actualWeatherID;
	}

	auto player = RE::PlayerCharacter::GetSingleton();
	if (!player) {
		return actualWeatherID;
	}

	RE::TESObjectCELL* parentCell = nullptr;
	try {
		parentCell = player->GetParentCell();
	} catch (...) {
		return actualWeatherID;
	}

	if (!parentCell) {
		return actualWeatherID;
	}

	uint32_t worldSpaceID = 0;
	uint32_t locationID = 0;

	try {
		// FO4: CommonLibF4 exposes worldSpace directly, in a union with tempDataOffset, so it is read for exterior cells only.
		if (auto worldSpace = parentCell->IsInterior() ? nullptr : parentCell->worldSpace) {
			worldSpaceID = PresetFormID(worldSpace->GetFormID());
		}

		if (auto location = parentCell->GetLocation()) {
			locationID = PresetFormID(location->GetFormID());
		}
	} catch (...) {
		return actualWeatherID;
	}

	if (locationID == 0) {
		return actualWeatherID;
	}

	auto worldIt = locationWeatherMap.find(worldSpaceID);
	if (worldIt == locationWeatherMap.end()) {
		return actualWeatherID;
	}

	auto locIt = worldIt->second.find(locationID);
	if (locIt != worldIt->second.end()) {
		return locIt->second;
	}

	return actualWeatherID;
}

uint32_t WeatherManager::GetWeatherIndex(uint32_t weatherID) const
{
	auto& effectManager = EffectManager::GetSingleton();
	if (!SettingManager::GetSingleton().GetValue<bool>(effectManager.ids.enableMultipleWeathers)) {
		return 0;
	}

	auto it = weatherIDMap.find(weatherID);
	if (it == weatherIDMap.end()) {
		return 0;
	}

	// LoadWeatherList only keeps sections starting with "WEATHER", e.g. WEATHER002 -> 2
	const std::string& sectionName = it->second;
	constexpr size_t prefixLength = sizeof("WEATHER") - 1;
	uint32_t index = 0;
	const char* sectionEnd = sectionName.data() + sectionName.size();
	const auto result = std::from_chars(sectionName.data() + prefixLength, sectionEnd, index);
	return result.ec == std::errc() && result.ptr == sectionEnd ? index : 0;
}

std::unordered_map<std::string, std::filesystem::path> WeatherManager::GetWeatherFiles() const
{
	std::unordered_map<std::string, std::filesystem::path> result;

	for (const auto& [sectionName, entry] : weatherEntries) {
		std::filesystem::path weatherFilePath = PresetManager::GetSingleton().GetENBSeriesPath() / entry.fileName;
		for (uint32_t weatherID : entry.weatherIDs) {
			result["weather_" + std::to_string(weatherID)] = weatherFilePath;
		}
	}

	return result;
}

std::vector<uint32_t> WeatherManager::GetWeathersSharingFile(const WeatherEntry& a_entry) const
{
	// The same file can be written with either slash, or with another case
	const auto file = [](const WeatherEntry& a_group) { return std::filesystem::path(a_group.fileName).lexically_normal(); };
	std::vector<uint32_t> weatherIDs;
	for (const auto& [sectionName, entry] : weatherEntries)
		if (_wcsicmp(file(entry).c_str(), file(a_entry).c_str()) == 0)
			weatherIDs.insert(weatherIDs.end(), entry.weatherIDs.begin(), entry.weatherIDs.end());
	return weatherIDs;
}
