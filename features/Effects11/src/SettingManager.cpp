#include "SettingManager.h"

#include "IniSerialization.h"
#include "Overlays/PresetOverlays.h"
#include "PresetManager.h"
#include "Utils/FileSystem.h"
#include "WeatherManager.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <tuple>

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");
}

static bool TryParseBool(const std::string& a_value, bool& a_out)
{
	std::string s = a_value;
	s.erase(0, s.find_first_not_of(" \t\r\n"));
	s.erase(s.find_last_not_of(" \t\r\n") + 1);
	std::transform(s.begin(), s.end(), s.begin(), ::tolower);
	if (s == "true" || s == "1") {
		a_out = true;
		return true;
	}
	if (s == "false" || s == "0") {
		a_out = false;
		return true;
	}
	return false;
}

static bool TryParseFloat(const std::string& a_value, float& a_out)
{
	if (a_value.empty())
		return false;
	try {
		size_t pos;
		a_out = std::stof(a_value, &pos);
		for (size_t i = pos; i < a_value.size(); ++i) {
			if (!std::isspace(static_cast<unsigned char>(a_value[i]))) {
				return false;
			}
		}
		// stof accepts "nan"/"inf", and std::clamp lets NaN through
		return std::isfinite(a_out);
	} catch (...) {
		return false;
	}
}

static bool TryParseWeatherID(const std::string& a_key, uint32_t& a_out)
{
	const std::string prefix = "weather_";
	if (a_key.size() <= prefix.size() || a_key.compare(0, prefix.size(), prefix) != 0) {
		return false;
	}

	try {
		std::string idStr = a_key.substr(prefix.size());
		size_t pos;
		a_out = std::stoul(idStr, &pos);
		return pos == idStr.size();
	} catch (...) {
		return false;
	}
}

SettingManager& SettingManager::GetSingleton()
{
	static SettingManager instance;
	return instance;
}

void SettingManager::RegisterSettingInternal(Setting& setting)
{
	// Already holding unique_lock from public Register... methods
	if (categories.find(setting.category) == categories.end()) {
		categoryOrder.push_back(setting.category);
	}

	auto& cat = categories[setting.category];
	auto it = cat.settings.find(setting.key);

	if (it == cat.settings.end()) {
		setting.id = static_cast<uint32_t>(allSettings.size());
		setting.lastSavedValue = setting.currentValue;
		cat.settings[setting.key] = setting.id;
		cat.settingOrder.push_back(setting.key);
		allSettings.push_back(setting);
	} else {
		// Update existing setting info but keep the same ID and values
		uint32_t existingID = it->second;
		const auto& existing = allSettings[existingID];
		setting.id = existingID;
		setting.legacyKeys = existing.legacyKeys;
		// A type change would leave a mismatched variant, so the new default wins
		if (existing.type == setting.type) {
			setting.currentValue = existing.currentValue;
			setting.lastSavedValue = existing.lastSavedValue;
			setting.baseDefined = existing.baseDefined;
			setting.lastSavedDefined = existing.lastSavedDefined;
		} else {
			L->warn("[SettingManager] Setting {}:{} re-registered with a different type, resetting to default", setting.category, setting.key);
			setting.lastSavedValue = setting.currentValue;
			// Cached weather buckets would otherwise keep the old-typed variant at this ID, and
			// safeGet<T>() would silently return T{} instead of falling back to the new default.
			for (auto& [weatherID, data] : weatherData) {
				if (existingID < data.size())
					data[existingID] = setting.currentValue;
			}
			for (auto& [weatherID, data] : lastSavedWeatherData) {
				if (existingID < data.size())
					data[existingID] = setting.currentValue;
			}
		}
		allSettings[existingID] = setting;
	}

	if (setting.type == SettingType::Bool && setting.key == "EnableMultipleWeathers" && setting.category == "WEATHER")
		multipleWeathersSettingID = setting.id;
	if (setting.type == SettingType::Float && setting.key == "CloudsEdgeIntensity" && setting.category == "SKY")
		cloudEdgeID = setting.id;
}

bool SettingManager::IsWeatherSystemEnabledInternal() const
{
	if (multipleWeathersSettingID >= allSettings.size())
		return false;
	auto* enabled = std::get_if<bool>(&allSettings[multipleWeathersSettingID].currentValue);
	return enabled && *enabled;
}

/** @brief The weather's defined-period mask for the setting, 0 if it has none. */
static uint8_t DefinedMaskIn(const std::unordered_map<uint32_t, std::vector<uint8_t>>& a_defined, uint32_t weatherID, uint32_t settingID)
{
	auto definedIt = a_defined.find(weatherID);
	return definedIt != a_defined.end() && settingID < definedIt->second.size() ? definedIt->second[settingID] : uint8_t{ 0 };
}

template <typename T>
static constexpr bool isTimeOfDayType = std::is_same_v<T, TimeOfDayValue> || std::is_same_v<T, ColorTimeOfDayValue>;

/** @brief Mask bit for one time-of-day period. */
static constexpr uint8_t PeriodBit(int a_period)
{
	return static_cast<uint8_t>(1u << a_period);
}

/** @brief Bitmask of the periods where a_after differs from a_before; scalars report every period. */
template <typename T>
static uint8_t ChangedPeriods(const SettingValue& a_before, const T& a_after)
{
	if constexpr (isTimeOfDayType<T>) {
		const auto* before = std::get_if<T>(&a_before);
		uint8_t mask = 0;
		for (int i = 0; i < T::Total; ++i) {
			if (!before || !(before->values[i] == a_after.values[i]))
				mask |= PeriodBit(i);
		}
		return mask;
	} else {
		return AllPeriodsMask;
	}
}

uint8_t SettingManager::GetWeatherDefinedMask(uint32_t weatherID, uint32_t settingID) const
{
	return DefinedMaskIn(weatherDefined, weatherID, settingID);
}

SettingValue SettingManager::ResolveWeatherValue(uint32_t weatherID, uint32_t settingID) const
{
	assert(settingID < allSettings.size());
	const SettingValue& base = allSettings[settingID].currentValue;
	auto weatherIt = weatherData.find(weatherID);
	const uint8_t definedMask = GetWeatherDefinedMask(weatherID, settingID);
	if (weatherIt == weatherData.end() || settingID >= weatherIt->second.size() || !definedMask)
		return base;

	const SettingValue& weather = weatherIt->second[settingID];
	if (definedMask == AllPeriodsMask || base.index() != weather.index())
		return weather;

	return std::visit([&](const auto& baseValue) -> SettingValue {
		using T = std::decay_t<decltype(baseValue)>;
		if constexpr (isTimeOfDayType<T>) {
			T merged = baseValue;
			const T& weatherValue = std::get<T>(weather);
			for (int i = 0; i < T::Total; ++i) {
				if (definedMask & PeriodBit(i))
					merged.values[i] = weatherValue.values[i];
			}
			return merged;
		} else {
			return weather;
		}
	},
		base);
}

std::vector<SettingValue>& SettingManager::WeatherValuesFor(uint32_t weatherID)
{
	auto& data = weatherData[weatherID];
	for (size_t i = data.size(); i < allSettings.size(); ++i)
		data.push_back(allSettings[i].currentValue);
	return data;
}

std::vector<uint8_t>& SettingManager::WeatherDefinedFor(uint32_t weatherID)
{
	auto& defined = weatherDefined[weatherID];
	if (defined.size() < allSettings.size())
		defined.resize(allSettings.size(), 0);
	return defined;
}

const Setting* SettingManager::GetSettingInfo(uint32_t id) const
{
	std::shared_lock lock(mutex);
	return id < allSettings.size() ? &allSettings[id] : nullptr;
}

SettingManager::StoredValue SettingManager::GetStoredValue(uint32_t id, uint32_t weatherID) const
{
	std::shared_lock lock(mutex);
	assert(id < allSettings.size());
	if (!weatherID)
		return { allSettings[id].currentValue, AllPeriodsMask };
	const auto weatherIt = weatherData.find(weatherID);
	if (weatherIt == weatherData.end() || id >= weatherIt->second.size())
		return { allSettings[id].currentValue, 0 };
	return { weatherIt->second[id], GetWeatherDefinedMask(weatherID, id) };
}

void SettingManager::SetStoredValue(uint32_t id, uint32_t weatherID, const StoredValue& stored)
{
	std::unique_lock lock(mutex);
	assert(id < allSettings.size());
	if (!weatherID) {
		allSettings[id].currentValue = stored.value;
		return;
	}
	const auto* entry = WeatherManager::GetSingleton().FindWeatherEntry(weatherID);
	if (!entry)
		return;
	for (uint32_t linkedID : entry->weatherIDs) {
		WeatherValuesFor(linkedID)[id] = stored.value;
		WeatherDefinedFor(linkedID)[id] = stored.definedMask;
	}
}

/** @brief A bool setting ready for RegisterSettingInternal. */
static Setting MakeBoolSetting(const std::string& key, const std::string& category, bool defaultValue, bool hasWeatherSupport)
{
	Setting setting;
	setting.key = key;
	setting.category = category;
	setting.type = SettingType::Bool;
	setting.hasWeatherSupport = hasWeatherSupport;
	setting.defaultValue = defaultValue;
	setting.currentValue = defaultValue;
	return setting;
}

void SettingManager::RegisterBoolSetting(const std::string& key, const std::string& category,
	bool defaultValue, bool hasWeatherSupport)
{
	std::unique_lock lock(mutex);
	Setting setting = MakeBoolSetting(key, category, defaultValue, hasWeatherSupport);
	RegisterSettingInternal(setting);
}

void SettingManager::RegisterFloatSetting(const std::string& key, const std::string& category,
	float defaultValue, float minValue, float maxValue, float step, bool hasWeatherSupport)
{
	std::unique_lock lock(mutex);
	Setting setting;
	setting.key = key;
	setting.category = category;
	setting.type = SettingType::Float;
	setting.hasWeatherSupport = hasWeatherSupport;
	setting.defaultValue = defaultValue;
	setting.currentValue = defaultValue;
	setting.minValue = minValue;
	setting.maxValue = maxValue;
	setting.step = step;

	RegisterSettingInternal(setting);
}

void SettingManager::RegisterTimeOfDaySetting(const std::string& key, const std::string& category,
	float defaultValue, float minValue, float maxValue, float step, bool hasWeatherSupport)
{
	std::unique_lock lock(mutex);
	TimeOfDayValue timeOfDayDefault;
	for (int i = 0; i < TimeOfDayValue::Total; ++i) {
		timeOfDayDefault.values[i] = defaultValue;
	}

	Setting setting;
	setting.key = key;
	setting.category = category;
	setting.type = SettingType::TimeOfDay;
	setting.hasWeatherSupport = hasWeatherSupport;
	setting.defaultValue = timeOfDayDefault;
	setting.currentValue = timeOfDayDefault;
	setting.minValue = minValue;
	setting.maxValue = maxValue;
	setting.step = step;

	RegisterSettingInternal(setting);
}

void SettingManager::RegisterColorTimeOfDaySetting(const std::string& key, const std::string& category,
	float3 defaultValue, bool hasWeatherSupport)
{
	std::unique_lock lock(mutex);
	ColorTimeOfDayValue colorTimeOfDayDefault;
	for (int i = 0; i < ColorTimeOfDayValue::Total; ++i) {
		colorTimeOfDayDefault.values[i] = defaultValue;
	}

	Setting setting;
	setting.key = key;
	setting.category = category;
	setting.type = SettingType::ColorTimeOfDay;
	setting.hasWeatherSupport = hasWeatherSupport;
	setting.defaultValue = colorTimeOfDayDefault;
	setting.currentValue = colorTimeOfDayDefault;

	RegisterSettingInternal(setting);

	// ENB gives every colour filter its own HDRWeighting switch
	Setting hdrWeighting = MakeBoolSetting(key + "HDRWeighting", category, false, hasWeatherSupport);
	RegisterSettingInternal(hdrWeighting);
	allSettings[setting.id].hdrWeightingID = hdrWeighting.id;
}

template <typename T>
T SettingManager::GetValue(std::string_view key, std::string_view category, bool rawValue)
{
	std::shared_lock lock(mutex);
	uint32_t id = GetSettingIDInternal(key, category);
	if (id == 0xFFFFFFFF) {
		return T{};
	}
	return GetValueInternal<T>(id, rawValue);
}

template <typename T>
T SettingManager::GetValue(uint32_t id, bool rawValue)
{
	std::shared_lock lock(mutex);
	return GetValueInternal<T>(id, rawValue);
}

template <typename T>
T SettingManager::GetValueInternal(uint32_t id, bool rawValue, float weatherBlendOverride) const
{
	if (id >= allSettings.size()) {
		return T{};
	}

	const auto& setting = allSettings[id];
	if constexpr (std::is_same_v<T, float>) {
		if (id == cloudEdgeID && !setting.HasBaseValue() && (cloudEdgePeriods || !cloudEdgeWeather.empty()))
			return GetLegacyCloudEdge(rawValue, weatherBlendOverride);
	}

	auto safeGet = [](const SettingValue& v) -> T {
		if (auto* p = std::get_if<T>(&v))
			return *p;
		return T{};
	};

	if (setting.hasWeatherSupport && IsWeatherSystemEnabledInternal()) {
		const auto& categorySettings = categories.at(setting.category);
		bool isInterior = (timeOfDay2[2] + timeOfDay2[3]) > 0.5f;
		bool shouldIgnoreWeather = isInterior ?
		                               categorySettings.ignoreWeatherSystemInterior :
		                               categorySettings.ignoreWeatherSystem;

		if (shouldIgnoreWeather) {
			return safeGet(setting.currentValue);
		}

		auto currentIt = weatherData.find(currentWeatherID);
		auto lastIt = weatherData.find(lastWeatherID);

		if (currentIt != weatherData.end() || lastIt != weatherData.end()) {
			SettingValue currentValue = ResolveWeatherValue(currentWeatherID, id);
			SettingValue lastValue = ResolveWeatherValue(lastWeatherID, id);

			const float liveBlend = threadWeatherBlend >= 0.0f ? threadWeatherBlend : weatherBlendFactor;
			const float blend = weatherBlendOverride >= 0.0f ? weatherBlendOverride : liveBlend;
			if (rawValue) {
				return safeGet(blend > 0.5f ? currentValue : lastValue);
			}

			SettingValue blendedValue = InterpolateValues(lastValue, currentValue, blend);
			return safeGet(blendedValue);
		}
	}

	return safeGet(setting.currentValue);
}

template <typename T>
void SettingManager::SetValue(uint32_t id, const T& value)
{
	std::unique_lock lock(mutex);
	SetValueInternal<T>(id, value);
}

template <typename T>
void SettingManager::SetValueInternal(uint32_t id, const T& value)
{
	if (id >= allSettings.size()) {
		return;
	}

	auto& setting = allSettings[id];

	if (setting.hasWeatherSupport && IsWeatherSystemEnabledInternal()) {
		const auto& categorySettings = categories.at(setting.category);
		bool isInterior = (timeOfDay2[2] + timeOfDay2[3]) > 0.5f;
		bool shouldIgnoreWeather = isInterior ?
		                               categorySettings.ignoreWeatherSystemInterior :
		                               categorySettings.ignoreWeatherSystem;

		if (shouldIgnoreWeather) {
			setting.baseDefined = true;
			setting.currentValue = value;
			return;
		}

		uint32_t targetWeatherID = (weatherBlendFactor > 0.5f) ? currentWeatherID : lastWeatherID;

		// Update all weather IDs sharing the same file
		auto& weatherManager = WeatherManager::GetSingleton();
		auto* entry = weatherManager.FindWeatherEntry(targetWeatherID);
		if (!entry) {
			setting.baseDefined = true;
			setting.currentValue = value;
			return;
		}

		// Only the periods the edit changed become weather-defined; the rest keep following enbseries.ini
		const uint8_t editedPeriods = ChangedPeriods(ResolveWeatherValue(targetWeatherID, id), value);
		// FO4: several weather groups can name the same file.
		for (uint32_t linkedID : weatherManager.GetWeathersSharingFile(*entry)) {
			WeatherValuesFor(linkedID)[id] = value;
			WeatherDefinedFor(linkedID)[id] |= editedPeriods;
		}
		return;
	}

	setting.baseDefined = true;
	setting.currentValue = value;
}

bool SettingManager::HasBaseValue(std::string_view key, std::string_view category) const
{
	std::shared_lock lock(mutex);
	const auto id = GetSettingIDInternal(key, category);
	return id < allSettings.size() && allSettings[id].HasBaseValue();
}

float SettingManager::GetNightWeight() const
{
	std::shared_lock lock(mutex);
	return timeOfDay2[1];
}

float SettingManager::GetSceneFloat(std::string_view key, std::string_view category, std::string_view interiorKey) const
{
	std::shared_lock lock(mutex);
	const auto baseID = GetSettingIDInternal(key, category);
	if (baseID >= allSettings.size() || allSettings[baseID].type != SettingType::Float)
		return 0.0f;
	const auto id = interiorKey.empty() ? baseID : GetSettingIDInternal(interiorKey, category);
	const float exterior = std::get<float>(allSettings[baseID].currentValue);
	if (id >= allSettings.size() || allSettings[id].type != SettingType::Float)
		return exterior;

	const auto& setting = allSettings[id];
	const float base = setting.HasBaseValue() ? std::get<float>(setting.currentValue) : exterior;
	if (!setting.hasWeatherSupport || !IsWeatherSystemEnabledInternal())
		return base;
	const auto& options = categories.at(setting.category);
	if (interiorKey.empty() ? options.ignoreWeatherSystem : options.ignoreWeatherSystemInterior)
		return base;

	// FO4: a missing interior key inherits the base exterior value before each weather overrides it.
	const auto sample = [&](uint32_t weatherID) {
		return GetWeatherDefinedMask(weatherID, id) ? std::get<float>(ResolveWeatherValue(weatherID, id)) : base;
	};
	const float blend = threadWeatherBlend >= 0.0f ? threadWeatherBlend : weatherBlendFactor;
	return std::lerp(sample(lastWeatherID), sample(currentWeatherID), std::clamp(blend, 0.0f, 1.0f));
}

uint32_t SettingManager::GetSettingID(std::string_view key, std::string_view category) const
{
	std::shared_lock lock(mutex);
	return GetSettingIDInternal(key, category);
}

uint32_t SettingManager::GetSettingIDInternal(std::string_view key, std::string_view category) const
{
	auto catIt = categories.find(category);
	if (catIt != categories.end()) {
		auto setIt = catIt->second.settings.find(key);
		if (setIt != catIt->second.settings.end()) {
			return setIt->second;
		}
	}
	return 0xFFFFFFFF;
}

float SettingManager::GetInterpolatedTimeOfDayValue(std::string_view key, std::string_view category)
{
	std::shared_lock lock(mutex);
	uint32_t id = GetSettingIDInternal(key, category);
	if (id == 0xFFFFFFFF)
		return 0.0f;
	TimeOfDayValue timeOfDayValue = GetValueInternal<TimeOfDayValue>(id);
	return ComputeTimeOfDayInterpolation(timeOfDayValue);
}

float3 SettingManager::GetInterpolatedColorTimeOfDayValue(std::string_view key, std::string_view category)
{
	std::shared_lock lock(mutex);
	uint32_t id = GetSettingIDInternal(key, category);
	if (id == 0xFFFFFFFF)
		return {};
	ColorTimeOfDayValue colorTimeOfDayValue = GetValueInternal<ColorTimeOfDayValue>(id);
	return ComputeColorTimeOfDayInterpolation(colorTimeOfDayValue, GetValueInternal<bool>(allSettings[id].hdrWeightingID));
}

const Setting* SettingManager::GetSettingInfo(std::string_view key, std::string_view category) const
{
	std::shared_lock lock(mutex);
	uint32_t id = GetSettingIDInternal(key, category);
	if (id < allSettings.size())
		return &allSettings[id];
	return nullptr;
}

std::vector<std::string> SettingManager::GetSettingsByCategory(const std::string& category) const
{
	std::shared_lock lock(mutex);
	auto categoryIt = categories.find(category);
	if (categoryIt != categories.end()) {
		return categoryIt->second.settingOrder;
	}
	return {};
}

bool SettingManager::CategoryHasWeatherSupport(const std::string& category) const
{
	std::shared_lock lock(mutex);
	auto categoryIt = categories.find(category);
	if (categoryIt == categories.end())
		return false;

	for (const auto& [key, id] : categoryIt->second.settings) {
		if (allSettings[id].hasWeatherSupport) {
			return true;
		}
	}
	return false;
}

void SettingManager::SetCategoryExteriorOnly(const std::string& category, bool exteriorOnly)
{
	std::unique_lock lock(mutex);
	auto it = categories.find(category);
	if (it != categories.end())
		it->second.exteriorOnly = exteriorOnly;
}

bool SettingManager::IsCategoryExteriorOnly(const std::string& category) const
{
	std::shared_lock lock(mutex);
	auto it = categories.find(category);
	if (it == categories.end())
		return false;
	return it->second.exteriorOnly;
}

std::vector<std::string> SettingManager::GetCategories() const
{
	std::shared_lock lock(mutex);
	return categoryOrder;
}

void SettingManager::SetCategoryDependency(const std::string& category, const std::string& dependsOnKey, const std::string& dependsOnCategory)
{
	std::unique_lock lock(mutex);
	auto it = categories.find(category);
	if (it != categories.end()) {
		it->second.dependsOnKey = dependsOnKey;
		it->second.dependsOnCategory = dependsOnCategory;
	}
}

std::pair<std::string, std::string> SettingManager::GetCategoryDependency(const std::string& category) const
{
	std::shared_lock lock(mutex);
	auto it = categories.find(category);
	if (it == categories.end())
		return {};
	return { it->second.dependsOnKey, it->second.dependsOnCategory };
}

void SettingManager::SetSettingDependency(const std::string& key, const std::string& category, const std::string& dependsOnKey, const std::string& dependsOnCategory)
{
	std::unique_lock lock(mutex);
	uint32_t id = GetSettingIDInternal(key, category);
	if (id != 0xFFFFFFFF) {
		allSettings[id].dependsOnKey = dependsOnKey;
		allSettings[id].dependsOnCategory = dependsOnCategory;
	}
}

bool SettingManager::IsCategoryEnabled(const std::string& category)
{
	std::string depKey, depCategory;
	{
		std::shared_lock lock(mutex);
		auto it = categories.find(category);
		if (it == categories.end())
			return true;
		depKey = it->second.dependsOnKey;
		depCategory = it->second.dependsOnCategory;
	}
	if (depKey.empty())
		return true;
	return GetValue<bool>(depKey, depCategory);
}

bool SettingManager::IsSettingEnabled(const std::string& key, const std::string& category)
{
	std::string depKey, depCategory;
	{
		std::shared_lock lock(mutex);
		uint32_t id = GetSettingIDInternal(key, category);
		if (id == 0xFFFFFFFF)
			return true;
		depKey = allSettings[id].dependsOnKey;
		depCategory = allSettings[id].dependsOnCategory;
	}
	if (depKey.empty())
		return true;
	return GetValue<bool>(depKey, depCategory);
}

void SettingManager::SetSettingLegacyKey(const std::string& key, const std::string& category, const std::string& legacyKey)
{
	std::unique_lock lock(mutex);
	uint32_t id = GetSettingIDInternal(key, category);
	if (id == 0xFFFFFFFF)
		return;
	auto& legacyKeys = allSettings[id].legacyKeys;
	if (std::find(legacyKeys.begin(), legacyKeys.end(), legacyKey) == legacyKeys.end())
		legacyKeys.push_back(legacyKey);
}

bool SettingManager::IsWeatherSystemEnabled() const
{
	std::shared_lock lock(mutex);
	return IsWeatherSystemEnabledInternal();
}

void SettingManager::SetWeatherBlendFactors(uint32_t newCurrentWeatherID, uint32_t newLastWeatherID, float blendFactor)
{
	std::unique_lock lock(mutex);
	currentWeatherID = newCurrentWeatherID;
	lastWeatherID = newLastWeatherID;
	weatherBlendFactor = blendFactor;
}

static std::optional<TimeOfDayValue> ReadCloudEdgePeriods(const PresetIni& file, const Setting& setting, const std::optional<TimeOfDayValue>& base = {});

float SettingManager::GetLegacyCloudEdge(bool rawValue, float weatherBlendOverride) const
{
	const auto& setting = allSettings[cloudEdgeID];
	const float base = cloudEdgePeriods ? ComputeTimeOfDayInterpolation(*cloudEdgePeriods) : std::get<float>(setting.currentValue);
	if (cloudEdgeWeather.empty() || !IsWeatherSystemEnabledInternal())
		return base;
	const auto& options = categories.at(setting.category);
	const bool interior = timeOfDay2[2] + timeOfDay2[3] > 0.5f;
	if (interior ? options.ignoreWeatherSystemInterior : options.ignoreWeatherSystem)
		return base;

	const auto sample = [&](uint32_t id) {
		const auto it = cloudEdgeWeather.find(id);
		return it == cloudEdgeWeather.end() ? base : ComputeTimeOfDayInterpolation(it->second);
	};
	const float live = threadWeatherBlend >= 0.0f ? threadWeatherBlend : weatherBlendFactor;
	const float blend = weatherBlendOverride >= 0.0f ? weatherBlendOverride : live;
	return rawValue ? sample(blend > 0.5f ? currentWeatherID : lastWeatherID) :
	                  std::lerp(sample(lastWeatherID), sample(currentWeatherID), std::clamp(blend, 0.0f, 1.0f));
}

void SettingManager::LoadWeatherSettings(const std::vector<uint32_t>& weatherIDs, const std::filesystem::path& filePath)
{
	// FO4: the user can have saved values for a weather file the author did not ship.
	if (!std::filesystem::exists(filePath) && !PresetManager::GetSingleton().GetOverrides().HasWeather(filePath)) {
		L->warn("[SettingManager] Weather file not found: {}", Util::PathHelpers::ToUtf8(filePath));
		return;
	}

	if (weatherIDs.empty()) {
		return;
	}

	// Snapshot allSettings under a short shared lock
	std::vector<Setting> settingsCopy;
	std::optional<TimeOfDayValue> edgeBase;
	uint32_t edgeID;
	{
		std::shared_lock lock(mutex);
		settingsCopy = allSettings;
		edgeBase = cloudEdgePeriods;
		edgeID = cloudEdgeID;
	}

	// Do all file I/O without holding any lock
	std::vector<SettingValue> loadedValues(settingsCopy.size());
	std::vector<uint8_t> definedValues(settingsCopy.size(), 0);
	for (size_t i = 0; i < settingsCopy.size(); ++i) {
		loadedValues[i] = settingsCopy[i].currentValue;
	}
	const PresetIni file(filePath);
	const auto edges = edgeID < settingsCopy.size() ? ReadCloudEdgePeriods(file, settingsCopy[edgeID], edgeBase) : std::nullopt;
	for (auto& setting : settingsCopy) {
		if (setting.hasWeatherSupport) {
			setting.defaultValue = setting.currentValue;
			definedValues[setting.id] = LoadSettingFromFile(file, setting.category, setting.key, setting);
			loadedValues[setting.id] = setting.currentValue;
		}
	}

	// Store loaded values for all provided weather IDs under write lock
	{
		std::unique_lock lock(mutex);
		for (uint32_t weatherID : weatherIDs) {
			if (edges)
				cloudEdgeWeather[weatherID] = *edges;
			else
				cloudEdgeWeather.erase(weatherID);
			weatherData[weatherID] = loadedValues;
			lastSavedWeatherData[weatherID] = loadedValues;
			weatherDefined[weatherID] = definedValues;
			lastSavedWeatherDefined[weatherID] = definedValues;
		}
	}
}

bool SettingManager::SaveWeatherSettings(const std::string& weatherKey, const std::filesystem::path& filePath)
{
	assert(!Overlays::Manager::GetSingleton().IsApplied() && "save inside Overlays::Manager::RemovedScope");
	uint32_t weatherID;
	if (!TryParseWeatherID(weatherKey, weatherID)) {
		L->error("[SettingManager] Invalid weather key: {}", weatherKey);
		return false;
	}

	std::filesystem::path absPath = std::filesystem::absolute(filePath);

	std::vector<std::tuple<std::string, std::string, Setting, uint8_t>> settingsToWrite;
	std::vector<SettingValue> writtenValues;
	std::vector<uint8_t> writtenDefined;

	{
		std::shared_lock lock(mutex);
		auto weatherIt = weatherData.find(weatherID);
		if (weatherIt == weatherData.end()) {
			return true;
		}

		auto lastIt = lastSavedWeatherData.find(weatherID);
		const auto& weatherValues = weatherIt->second;

		for (const auto& setting : allSettings) {
			// Only write what the weather defines; the rest belongs to enbseries.ini
			const uint8_t definedMask = GetWeatherDefinedMask(weatherID, setting.id);
			if (setting.hasWeatherSupport && definedMask && setting.id < weatherValues.size()) {
				bool changed = true;
				// Newly defined periods must be written even if they match the snapshot, which held the enbseries.ini value
				const bool newlyDefined = (definedMask & ~DefinedMaskIn(lastSavedWeatherDefined, weatherID, setting.id)) != 0;
				if (!newlyDefined && lastIt != lastSavedWeatherData.end() && setting.id < lastIt->second.size()) {
					if (weatherValues[setting.id] == lastIt->second[setting.id]) {
						changed = false;
					}
				}

				if (changed) {
					Setting tempSetting = setting;
					tempSetting.currentValue = weatherValues[setting.id];
					settingsToWrite.emplace_back(setting.category, setting.key, tempSetting, definedMask);
				}
			}
		}

		writtenValues = weatherValues;
		if (const auto definedIt = weatherDefined.find(weatherID); definedIt != weatherDefined.end())
			writtenDefined = definedIt->second;
	}

	// Perform IO outside of lock to prevent deadlocks
	bool ok = true;
	for (const auto& [category, key, setting, definedMask] : settingsToWrite) {
		ok &= SaveSettingToFile(absPath, category, key, setting, definedMask);
	}

	if (!settingsToWrite.empty()) {
		// FO4: the values went to the preset overrides, so the flush is their atomic save and its result counts.
		ok &= PresetManager::GetSingleton().GetOverrides().Save();
	}

	if (!ok) {
		L->warn("[SettingManager] Failed to save weather file '{}'; the unsaved values are kept for the next save", Util::PathHelpers::ToUtf8(absPath));
		return false;
	}

	// FO4: every weather group that names this file holds the values just written.
	auto& weatherManager = WeatherManager::GetSingleton();
	const auto* entry = weatherManager.FindWeatherEntry(weatherID);
	std::unique_lock lock(mutex);
	for (uint32_t linkedID : entry ? weatherManager.GetWeathersSharingFile(*entry) : std::vector<uint32_t>{ weatherID }) {
		lastSavedWeatherData[linkedID] = writtenValues;
		lastSavedWeatherDefined[linkedID] = writtenDefined;
	}
	return true;
}

bool SettingManager::SaveAllWeatherSettings()
{
	auto& weatherManager = WeatherManager::GetSingleton();
	const auto& weatherFiles = weatherManager.GetWeatherFiles();

	// Deduplicate by file path to avoid redundant IO and overwrite bugs
	std::map<std::filesystem::path, std::string> uniqueFiles;
	for (const auto& [weatherKey, filePath] : weatherFiles) {
		if (uniqueFiles.find(filePath) == uniqueFiles.end()) {
			uniqueFiles[filePath] = weatherKey;
		}
	}

	bool ok = true;
	for (const auto& [filePath, weatherKey] : uniqueFiles) {
		ok &= SaveWeatherSettings(weatherKey, filePath);
	}
	return ok;
}

void SettingManager::ReloadAllWeatherSettings()
{
	{
		std::unique_lock lock(mutex);
		weatherData.clear();
		weatherDefined.clear();
		cloudEdgeWeather.clear();
	}
	auto& weatherManager = WeatherManager::GetSingleton();
	weatherManager.Initialize();
}

void SettingManager::SetTimeOfDayData(const float newTimeOfDay1[4], const float newTimeOfDay2[4])
{
	std::unique_lock lock(mutex);
	memcpy(timeOfDay1, newTimeOfDay1, sizeof(timeOfDay1));
	memcpy(timeOfDay2, newTimeOfDay2, sizeof(timeOfDay2));
}

void SettingManager::LoadFromFile(const std::filesystem::path& filePath)
{
	std::filesystem::path absPath = std::filesystem::absolute(filePath);

	if (!std::filesystem::exists(absPath)) {
		L->warn("[SettingManager] Settings file not found: {}, using defaults", Util::PathHelpers::ToUtf8(absPath));
		return;
	}

	// Snapshot settings and identify weather categories under brief shared lock
	std::vector<Setting> settingsCopy;
	std::vector<std::string> weatherCategories;
	uint32_t edgeID;
	{
		std::shared_lock lock(mutex);
		settingsCopy = allSettings;
		edgeID = cloudEdgeID;
		for (const auto& [catName, catData] : categories) {
			for (const auto& [key, settingID] : catData.settings) {
				if (allSettings[settingID].hasWeatherSupport) {
					weatherCategories.push_back(catName);
					break;
				}
			}
		}
	}

	// Do all file I/O without holding any lock
	const PresetIni file(absPath);
	for (auto& setting : settingsCopy) {
		setting.baseDefined = LoadSettingFromFile(file, setting.category, setting.key, setting) != 0;
		setting.lastSavedDefined = setting.baseDefined;
		setting.lastSavedValue = setting.currentValue;
	}

	const auto edges = edgeID < settingsCopy.size() ? ReadCloudEdgePeriods(file, settingsCopy[edgeID]) : std::nullopt;

	// Load weather ignore settings (I/O without lock)
	struct WeatherIgnoreData
	{
		std::string category;
		bool ignoreWeatherSystem = false;
		bool ignoreWeatherSystemInterior = true;
	};
	std::vector<WeatherIgnoreData> weatherIgnoreResults;
	for (const auto& category : weatherCategories) {
		WeatherIgnoreData data;
		data.category = category;

		// FO4: the user's overrides are read over the author's file.
		const auto& overrides = PresetManager::GetSingleton().GetOverrides();
		char buffer[256];
		// FO4: skin settings opt into weather. A separate interior inherits the exterior switch by default.
		const bool skin = category == "SUBSURFACESCATTERING";
		data.ignoreWeatherSystem = skin;
		overrides.ReadString(category.c_str(), "IgnoreWeatherSystem", "", buffer, sizeof(buffer), file);
		bool parsed;
		if (TryParseBool(buffer, parsed)) {
			data.ignoreWeatherSystem = parsed;
		}

		data.ignoreWeatherSystemInterior = !skin || data.ignoreWeatherSystem;
		overrides.ReadString(category.c_str(), "IgnoreWeatherSystemInterior", "", buffer, sizeof(buffer), file);
		if (TryParseBool(buffer, parsed)) {
			data.ignoreWeatherSystemInterior = parsed;
		}

		weatherIgnoreResults.push_back(std::move(data));
	}

	// Store results under unique lock
	{
		std::unique_lock lock(mutex);
		allSettings = std::move(settingsCopy);
		cloudEdgePeriods = edges;
		cloudEdgeWeather.clear();

		// Apply weather ignore settings
		for (const auto& data : weatherIgnoreResults) {
			auto catIt = categories.find(data.category);
			if (catIt != categories.end()) {
				catIt->second.ignoreWeatherSystem = data.ignoreWeatherSystem;
				catIt->second.ignoreWeatherSystemInterior = data.ignoreWeatherSystemInterior;
			}
		}

		// Sync lastSaved state for all categories
		for (auto& [catName, catData] : categories) {
			catData.lastSavedIgnoreWeatherSystem = catData.ignoreWeatherSystem;
			catData.lastSavedIgnoreWeatherSystemInterior = catData.ignoreWeatherSystemInterior;
		}

		lastSavedWeatherData = weatherData;
		lastSavedWeatherDefined = weatherDefined;
	}
}

bool SettingManager::SaveToFile(const std::filesystem::path& filePath)
{
	assert(!Overlays::Manager::GetSingleton().IsApplied() && "save inside Overlays::Manager::RemovedScope");
	std::filesystem::path absPath = std::filesystem::absolute(filePath);

	std::vector<std::tuple<std::string, std::string, Setting>> settingsToWrite;
	std::vector<std::tuple<std::string, bool, bool>> weatherSupportFlags;

	{
		std::shared_lock lock(mutex);
		for (const auto& setting : allSettings) {
			if (setting.baseDefined != setting.lastSavedDefined || !(setting.currentValue == setting.lastSavedValue))
				settingsToWrite.emplace_back(setting.category, setting.key, setting);
		}

		for (const auto& categoryName : categoryOrder) {
			const auto& categoryData = categories.at(categoryName);
			bool hasWeatherSupport = false;
			for (const auto& [key, settingID] : categoryData.settings) {
				if (allSettings[settingID].hasWeatherSupport) {
					hasWeatherSupport = true;
					break;
				}
			}

			if (hasWeatherSupport) {
				if (categoryData.ignoreWeatherSystem != categoryData.lastSavedIgnoreWeatherSystem ||
					categoryData.ignoreWeatherSystemInterior != categoryData.lastSavedIgnoreWeatherSystemInterior) {
					weatherSupportFlags.emplace_back(categoryName, categoryData.ignoreWeatherSystem, categoryData.ignoreWeatherSystemInterior);
				}
			}
		}
	}

	if (settingsToWrite.empty() && weatherSupportFlags.empty()) {
		return true;
	}

	// Perform IO outside of lock
	bool ok = true;
	for (const auto& [category, key, setting] : settingsToWrite) {
		ok &= SaveSettingToFile(absPath, category, key, setting);
	}

	// FO4: the author's enbseries.ini is never written; the values go to the preset overrides and the flush is their atomic save.
	auto& overrides = PresetManager::GetSingleton().GetOverrides();
	for (const auto& [category, ignoreOut, ignoreIn] : weatherSupportFlags) {
		ok &= overrides.WriteString(category.c_str(), "IgnoreWeatherSystem",
			ignoreOut ? "true" : "false", absPath);
		ok &= overrides.WriteString(category.c_str(), "IgnoreWeatherSystemInterior",
			ignoreIn ? "true" : "false", absPath);
	}

	ok &= overrides.Save();

	if (!ok) {
		L->warn("[SettingManager] Failed to save '{}'; the unsaved values are kept for the next save", Util::PathHelpers::ToUtf8(absPath));
		return false;
	}

	// The snapshot takes the written values, not the live ones, which may have changed during the IO
	std::unique_lock lock(mutex);
	for (const auto& [category, key, setting] : settingsToWrite) {
		allSettings[setting.id].lastSavedValue = setting.currentValue;
		allSettings[setting.id].lastSavedDefined = setting.baseDefined;
	}
	for (const auto& [category, ignoreOut, ignoreIn] : weatherSupportFlags) {
		auto& categoryData = categories.at(category);
		categoryData.lastSavedIgnoreWeatherSystem = ignoreOut;
		categoryData.lastSavedIgnoreWeatherSystemInterior = ignoreIn;
	}
	return true;
}

SettingValue SettingManager::InterpolateValues(const SettingValue& a, const SettingValue& b, float t) const
{
	if (a.index() != b.index()) {
		return t > 0.5f ? b : a;
	}

	return std::visit([&](auto&& valA) -> SettingValue {
		using T = std::decay_t<decltype(valA)>;
		const T& valB = std::get<T>(b);

		if constexpr (std::is_same_v<T, bool>) {
			return t > 0.5f ? valB : valA;
		} else if constexpr (std::is_same_v<T, float>) {
			return valA + t * (valB - valA);
		} else if constexpr (std::is_same_v<T, TimeOfDayValue>) {
			TimeOfDayValue result;
			for (int i = 0; i < 8; ++i) {
				result.values[i] = valA.values[i] + t * (valB.values[i] - valA.values[i]);
			}
			return result;
		} else if constexpr (std::is_same_v<T, ColorTimeOfDayValue>) {
			ColorTimeOfDayValue result;
			for (int i = 0; i < 8; ++i) {
				result.values[i] = valA.values[i] + t * (valB.values[i] - valA.values[i]);
			}
			return result;
		}
		return valB;
	},
		a);
}

float SettingManager::ComputeTimeOfDayInterpolation(const TimeOfDayValue& value) const
{
	return timeOfDay1[0] * value.values[TimeOfDayValue::Dawn] +
	       timeOfDay1[1] * value.values[TimeOfDayValue::Sunrise] +
	       timeOfDay1[2] * value.values[TimeOfDayValue::Day] +
	       timeOfDay1[3] * value.values[TimeOfDayValue::Sunset] +
	       timeOfDay2[0] * value.values[TimeOfDayValue::Dusk] +
	       timeOfDay2[1] * value.values[TimeOfDayValue::Night] +
	       timeOfDay2[2] * value.values[TimeOfDayValue::InteriorDay] +
	       timeOfDay2[3] * value.values[TimeOfDayValue::InteriorNight];
}

float3 SettingManager::ComputeColorTimeOfDayInterpolation(const ColorTimeOfDayValue& value, bool hdrWeighting) const
{
	static const float3 rec709Luminance{ 0.2126f, 0.7152f, 0.0722f };
	const float periodWeights[ColorTimeOfDayValue::Total] = { timeOfDay1[0], timeOfDay1[1], timeOfDay1[2], timeOfDay1[3],
		timeOfDay2[0], timeOfDay2[1], timeOfDay2[2], timeOfDay2[3] };

	float3 blended{};
	float weightSum = 0.0f;
	for (int i = 0; i < ColorTimeOfDayValue::Total; ++i) {
		const float weight = periodWeights[i] * (hdrWeighting ? value.values[i].Dot(rec709Luminance) : 1.0f);
		blended += value.values[i] * weight;
		weightSum += weight;
	}
	// Brighter filters take a larger share of the transition, so a dim tinted period fades out sooner
	return hdrWeighting && weightSum > 0.0f ? blended / weightSum : blended;
}

/** @brief Reads a raw ini value; returns false if the key is missing or empty. */
static bool ReadIniValue(const PresetIni& file, const std::string& section, const std::string& key, std::string& a_out)
{
	char buffer[256];
	// FO4: the user's overrides are read over the author's file.
	DWORD length = PresetManager::GetSingleton().GetOverrides().ReadString(section.c_str(), key.c_str(), "", buffer, sizeof(buffer), file);
	if (length == 0)
		return false;
	a_out.assign(buffer, length);
	return true;
}

// FO4: a valid scalar, including a saved slider edit, supersedes the older period keys.
static std::optional<TimeOfDayValue> ReadCloudEdgePeriods(const PresetIni& file, const Setting& setting, const std::optional<TimeOfDayValue>& base)
{
	if (setting.HasBaseValue())
		return std::nullopt;
	TimeOfDayValue periods{};
	if (base)
		periods = *base;
	else
		std::ranges::fill(periods.values, std::get<float>(setting.defaultValue));

	std::string text;
	float value;
	bool found = false;
	for (int i = 0; i < TimeOfDayValue::Total; ++i) {
		if (ReadIniValue(file, setting.category, setting.key + kTimeOfDayNames[i], text) && TryParseFloat(text, value)) {
			periods.values[i] = std::clamp(value, setting.minValue, setting.maxValue);
			found = true;
		}
	}
	return found ? std::optional{ periods } : std::nullopt;
}

/** @brief Parses exactly three comma-separated floats, clamping each to [a_min, a_max]. */
static bool TryParseColor(const std::string& a_value, float a_min, float a_max, float3& a_out)
{
	std::stringstream ss(a_value);
	std::string item;
	float components[3];
	int count = 0;

	while (std::getline(ss, item, ',')) {
		float parsed;
		if (count >= 3 || !TryParseFloat(item, parsed))
			return false;
		components[count++] = std::clamp(parsed, a_min, a_max);
	}

	if (count != 3)
		return false;

	a_out = { components[0], components[1], components[2] };
	return true;
}

uint8_t SettingManager::LoadSettingFromFile(const PresetIni& file, const std::string& section, const std::string& key, Setting& setting)
{
	// Later keys override earlier ones, so the canonical key goes last to win over legacy names
	std::vector<std::string> keys{ setting.legacyKeys };
	keys.push_back(key);
	uint8_t foundMask = 0;

	switch (setting.type) {
	case SettingType::Bool:
		{
			bool value = std::get<bool>(setting.defaultValue);
			for (const auto& k : keys) {
				std::string str;
				bool parsed;
				if (ReadIniValue(file, section, k, str) && TryParseBool(str, parsed)) {
					value = parsed;
					foundMask = AllPeriodsMask;
				}
			}
			setting.currentValue = value;
			break;
		}
	case SettingType::Float:
		{
			float value = std::get<float>(setting.defaultValue);
			for (const auto& k : keys) {
				std::string str;
				float parsed;
				if (ReadIniValue(file, section, k, str) && TryParseFloat(str, parsed)) {
					value = std::clamp(parsed, setting.minValue, setting.maxValue);
					foundMask = AllPeriodsMask;
				}
			}
			setting.currentValue = value;
			break;
		}
	case SettingType::TimeOfDay:
		{
			TimeOfDayValue timeOfDayValue = std::get<TimeOfDayValue>(setting.defaultValue);

			for (const auto& k : keys) {
				std::string str;
				float parsed;
				if (ReadIniValue(file, section, k, str) && TryParseFloat(str, parsed)) {
					std::fill(std::begin(timeOfDayValue.values), std::end(timeOfDayValue.values), std::clamp(parsed, setting.minValue, setting.maxValue));
					foundMask = AllPeriodsMask;
				}

				for (int i = 0; i < 8; ++i) {
					if (ReadIniValue(file, section, k + kTimeOfDayNames[i], str) && TryParseFloat(str, parsed)) {
						timeOfDayValue.values[i] = std::clamp(parsed, setting.minValue, setting.maxValue);
						foundMask |= PeriodBit(i);
					}
				}
			}

			setting.currentValue = timeOfDayValue;
			break;
		}
	case SettingType::ColorTimeOfDay:
		{
			ColorTimeOfDayValue colorTimeOfDayValue = std::get<ColorTimeOfDayValue>(setting.defaultValue);

			for (const auto& k : keys) {
				std::string str;
				float3 parsed;
				if (ReadIniValue(file, section, k, str) && TryParseColor(str, setting.minValue, setting.maxValue, parsed)) {
					std::fill(std::begin(colorTimeOfDayValue.values), std::end(colorTimeOfDayValue.values), parsed);
					foundMask = AllPeriodsMask;
				}

				for (int i = 0; i < 8; ++i) {
					if (ReadIniValue(file, section, k + kTimeOfDayNames[i], str) && TryParseColor(str, setting.minValue, setting.maxValue, parsed)) {
						colorTimeOfDayValue.values[i] = parsed;
						foundMask |= PeriodBit(i);
					}
				}
			}

			setting.currentValue = colorTimeOfDayValue;
			break;
		}
	}
	return foundMask;
}

bool SettingManager::SaveSettingToFile(const std::filesystem::path& filePath, const std::string& section, const std::string& key, const Setting& setting, uint8_t periodMask)
{
	bool ok = true;
	const auto write = [&](const std::string& a_key, const char* a_value) {
		// FO4: the author's file is never written; the value goes to the preset overrides, which the caller saves.
		if (!PresetManager::GetSingleton().GetOverrides().WriteString(section.c_str(), a_key.c_str(), a_value, filePath)) {
			L->warn("[SettingManager] Failed to write [{}] {} to '{}'", section, a_key, Util::PathHelpers::ToUtf8(filePath));
			ok = false;
		}
	};
	switch (setting.type) {
	case SettingType::Bool:
		{
			bool value = std::get<bool>(setting.currentValue);
			write(key, value ? "true" : "false");
			break;
		}
	case SettingType::Float:
		{
			float value = std::get<float>(setting.currentValue);
			std::string formatted = Effects11Util::Ini::FormatFloat(value);
			write(key, formatted.c_str());
			break;
		}
	case SettingType::TimeOfDay:
		{
			const TimeOfDayValue& timeOfDayValue = std::get<TimeOfDayValue>(setting.currentValue);

			for (int i = 0; i < 8; ++i) {
				if (!(periodMask & PeriodBit(i)))
					continue;
				std::string fullKey = key + kTimeOfDayNames[i];
				std::string formatted = Effects11Util::Ini::FormatFloat(timeOfDayValue.values[i]);
				write(fullKey, formatted.c_str());
			}
			break;
		}
	case SettingType::ColorTimeOfDay:
		{
			const ColorTimeOfDayValue& colorTimeOfDayValue = std::get<ColorTimeOfDayValue>(setting.currentValue);

			for (int i = 0; i < 8; ++i) {
				if (!(periodMask & PeriodBit(i)))
					continue;
				std::string fullKey = key + kTimeOfDayNames[i];
				const auto& color = colorTimeOfDayValue.values[i];
				const float rgb[3] = { color.x, color.y, color.z };
				std::string formatted = Effects11Util::Ini::FormatFloatList(rgb);
				write(fullKey, formatted.c_str());
			}
			break;
		}
	}
	return ok;
}

void SettingManager::LoadWeatherIgnoreSettings(const std::filesystem::path& filePath)
{
	const PresetIni file(filePath);
	// Caller must hold unique lock on mutex
	for (auto& [category, categoryData] : categories) {
		bool hasWeatherSupport = false;
		for (const auto& [key, settingID] : categoryData.settings) {
			if (allSettings[settingID].hasWeatherSupport) {
				hasWeatherSupport = true;
				break;
			}
		}

		if (hasWeatherSupport) {
			// FO4: the user's overrides are read over the author's file.
			const auto& overrides = PresetManager::GetSingleton().GetOverrides();
			char buffer1[256];
			overrides.ReadString(category.c_str(), "IgnoreWeatherSystem", "false", buffer1, sizeof(buffer1), file);
			bool parsed;
			if (TryParseBool(buffer1, parsed)) {
				categoryData.ignoreWeatherSystem = parsed;
			}

			char buffer2[256];
			overrides.ReadString(category.c_str(), "IgnoreWeatherSystemInterior", "true", buffer2, sizeof(buffer2), file);
			if (TryParseBool(buffer2, parsed)) {
				categoryData.ignoreWeatherSystemInterior = parsed;
			}
		}

		categoryData.lastSavedIgnoreWeatherSystem = categoryData.ignoreWeatherSystem;
		categoryData.lastSavedIgnoreWeatherSystemInterior = categoryData.ignoreWeatherSystemInterior;
	}
}

bool SettingManager::GetIgnoreWeatherSystem(const std::string& category) const
{
	std::shared_lock lock(mutex);
	auto categoryIt = categories.find(category);
	return categoryIt != categories.end() ? categoryIt->second.ignoreWeatherSystem : false;
}

bool SettingManager::GetIgnoreWeatherSystemInterior(const std::string& category) const
{
	std::shared_lock lock(mutex);
	auto categoryIt = categories.find(category);
	return categoryIt != categories.end() ? categoryIt->second.ignoreWeatherSystemInterior : true;
}

void SettingManager::SetIgnoreWeatherSystem(const std::string& category, bool ignore)
{
	std::unique_lock lock(mutex);
	categories[category].ignoreWeatherSystem = ignore;
}

void SettingManager::SetIgnoreWeatherSystemInterior(const std::string& category, bool ignore)
{
	std::unique_lock lock(mutex);
	categories[category].ignoreWeatherSystemInterior = ignore;
}

std::function<void()> SettingManager::CaptureLoadedSettings()
{
	std::shared_lock lock(mutex);
	// A preset reload replaces the values and weather masks. The registered IDs and clock stay put.
	return [this, settings = allSettings, groups = categories,
			   weather = weatherData, saved = lastSavedWeatherData, defined = weatherDefined, savedDefined = lastSavedWeatherDefined,
			   edgePeriods = cloudEdgePeriods, edgeWeather = cloudEdgeWeather]() mutable {
		std::unique_lock writeLock(mutex);
		allSettings.swap(settings);
		categories.swap(groups);
		weatherData.swap(weather);
		lastSavedWeatherData.swap(saved);
		weatherDefined.swap(defined);
		lastSavedWeatherDefined.swap(savedDefined);
		cloudEdgePeriods.swap(edgePeriods);
		cloudEdgeWeather.swap(edgeWeather);
	};
}

void SettingManager::Load()
{
	// Every reload path (Initialize, ReloadActive, ReloadShaders, Revert) runs this first
	Overlays::Manager::GetSingleton().RestoreBeforeReload();
	// FO4: the user's overrides for the active preset are read first, since every load below layers them over the author's files.
	PresetManager::GetSingleton().LoadOverrides();
	LoadFromFile(PresetManager::GetSingleton().GetENBSeriesIniPath());
	ReloadAllWeatherSettings();
}

bool SettingManager::Save()
{
	const bool baseSaved = SaveToFile(PresetManager::GetSingleton().GetENBSeriesIniPath());
	return SaveAllWeatherSettings() && baseSaved;
}

// Explicit template instantiations
template bool SettingManager::GetValue<bool>(std::string_view key, std::string_view category, bool rawValue);
template float SettingManager::GetValue<float>(std::string_view key, std::string_view category, bool rawValue);
template TimeOfDayValue SettingManager::GetValue<TimeOfDayValue>(std::string_view key, std::string_view category, bool rawValue);
template ColorTimeOfDayValue SettingManager::GetValue<ColorTimeOfDayValue>(std::string_view key, std::string_view category, bool rawValue);

template bool SettingManager::GetValue<bool>(uint32_t id, bool rawValue);
template float SettingManager::GetValue<float>(uint32_t id, bool rawValue);
template TimeOfDayValue SettingManager::GetValue<TimeOfDayValue>(uint32_t id, bool rawValue);
template ColorTimeOfDayValue SettingManager::GetValue<ColorTimeOfDayValue>(uint32_t id, bool rawValue);

template void SettingManager::SetValue<bool>(uint32_t id, const bool& value);
template void SettingManager::SetValue<float>(uint32_t id, const float& value);
template void SettingManager::SetValue<TimeOfDayValue>(uint32_t id, const TimeOfDayValue& value);
template void SettingManager::SetValue<ColorTimeOfDayValue>(uint32_t id, const ColorTimeOfDayValue& value);

template bool SettingManager::GetValueInternal<bool>(uint32_t id, bool rawValue, float weatherBlendOverride) const;
template float SettingManager::GetValueInternal<float>(uint32_t id, bool rawValue, float weatherBlendOverride) const;
template TimeOfDayValue SettingManager::GetValueInternal<TimeOfDayValue>(uint32_t id, bool rawValue, float weatherBlendOverride) const;
template ColorTimeOfDayValue SettingManager::GetValueInternal<ColorTimeOfDayValue>(uint32_t id, bool rawValue, float weatherBlendOverride) const;

template void SettingManager::SetValueInternal<bool>(uint32_t id, const bool& value);
template void SettingManager::SetValueInternal<float>(uint32_t id, const float& value);
template void SettingManager::SetValueInternal<TimeOfDayValue>(uint32_t id, const TimeOfDayValue& value);
template void SettingManager::SetValueInternal<ColorTimeOfDayValue>(uint32_t id, const ColorTimeOfDayValue& value);