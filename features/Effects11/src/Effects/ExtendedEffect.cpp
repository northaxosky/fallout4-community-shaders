#include "ExtendedEffect.h"

#ifdef ENABLE_ENB_EXTENDER

#	include <cmath>
#	include <sstream>

#	include "../EffectManager.h"
#	include "../IniSerialization.h"
#	include "../Overlays/PresetOverlays.h"
#	include "../PresetManager.h"
#	include "../SettingManager.h"
#	include "../WeatherManager.h"
#	include "Utils/FileSystem.h"

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");
}

void ExtendedEffect::Unload()
{
	weatherData.clear();
	dirtyWeatherFiles.clear();
	bindingCache.clear();
	weatherVarSlots.clear();
	weatherSlotOfVariable.clear();
	parsedWeatherData.clear();
	timeOfDayGroups.clear();
	Effect::Unload();
}

// Technique evaluation

int ExtendedEffect::ResolveTechniqueBinding(const std::string& variableName)
{
	auto cacheIt = bindingCache.find(variableName);
	if (cacheIt != bindingCache.end())
		return cacheIt->second;

	for (int i = 0; i < static_cast<int>(uiVariables.size()); ++i) {
		auto& uiVar = uiVariables[i];
		const std::string& uname = !uiVar.uniqueName.empty() ? uiVar.uniqueName : !uiVar.group.empty() ? uiVar.group + "." + uiVar.displayName :
		                                                                                                 uiVar.displayName;
		if (uname == variableName) {
			bindingCache[variableName] = i;
			return i;
		}
	}

	bindingCache[variableName] = -2;
	return -2;
}

bool ExtendedEffect::IsTechniqueEnabled(TechniqueInfo& info)
{
	for (auto& binding : info.bindings) {
		int idx = ResolveTechniqueBinding(binding.variableName);
		if (idx < 0)
			continue;

		auto& uiVar = uiVariables[idx];
		bool val = false;
		switch (uiVar.type) {
		case UIVariableType::Bool:
			val = uiVar.boolValue;
			break;
		case UIVariableType::Int:
			val = uiVar.intValue != 0;
			break;
		case UIVariableType::Float:
			{
				// NeedsDepth runs before the effect writes this frame's blended controls.
				const int slot = static_cast<size_t>(idx) < weatherSlotOfVariable.size() ? weatherSlotOfVariable[idx] : -1;
				val = (slot >= 0 ? BlendedComponent(CurrentWeatherBlend(), static_cast<size_t>(slot), 0) : uiVar.floatValue) != 0.0f;
				break;
			}
		default:
			val = true;
			break;
		}

		if (binding.inverted ? !val : val)
			continue;
		return false;
	}
	return true;
}

// Time-of-day interpolation

/** @brief Time period names, in the order of the weight table built in ApplyTimeOfDayInterpolation. */
static constexpr std::string_view PeriodNames[] = { "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night", "Interior" };

int ExtendedEffect::GetPeriodIndex(const std::string& period)
{
	const auto it = std::ranges::find(PeriodNames, period);
	return it != std::end(PeriodNames) ? static_cast<int>(it - std::begin(PeriodNames)) : -1;
}

void ExtendedEffect::RebuildTimeOfDayGroups()
{
	timeOfDayGroups.clear();

	// The first variable seen for a base decides the group's type and separation
	std::unordered_map<std::string, size_t> groupOfBase;

	for (size_t i = 0; i < uiVariables.size(); ++i) {
		auto& uiVar = uiVariables[i];
		if (uiVar.timePeriod.empty() || !uiVar.effectVariable)
			continue;
		const auto& name = uiVar.name;
		const auto& period = uiVar.timePeriod;
		if (name.size() <= period.size() || name.compare(name.size() - period.size(), period.size(), period) != 0)
			continue;

		std::string baseName = name.substr(0, name.size() - period.size());
		auto groupIt = groupOfBase.find(baseName);
		if (groupIt == groupOfBase.end()) {
			auto baseVarIt = variables.find(baseName);
			if (baseVarIt == variables.end())
				continue;
			auto* baseVar = baseVarIt->second.get();
			if (!baseVar || !baseVar->IsValid())
				continue;

			groupIt = groupOfBase.emplace(std::move(baseName), timeOfDayGroups.size()).first;
			timeOfDayGroups.push_back({ baseVar, GetComponentCount(uiVar.type), uiVar.separation == "ExteriorWeather", {} });
		}
		timeOfDayGroups[groupIt->second].entries.push_back({ i, GetPeriodIndex(period) });
	}
}

void ExtendedEffect::ApplyTimeOfDayInterpolation()
{
	if (timeOfDayGroups.empty())
		return;

	const auto& cd = EffectManager::GetSingleton().commonData;
	const float periodWeights[] = {
		cd.timeOfDay1[static_cast<int>(TimeOfDay1Index::Dawn)],
		cd.timeOfDay1[static_cast<int>(TimeOfDay1Index::Sunrise)],
		cd.timeOfDay1[static_cast<int>(TimeOfDay1Index::Day)],
		cd.timeOfDay1[static_cast<int>(TimeOfDay1Index::Sunset)],
		cd.timeOfDay2[static_cast<int>(TimeOfDay2Index::Dusk)],
		cd.timeOfDay2[static_cast<int>(TimeOfDay2Index::Night)],
		cd.eInteriorFactor
	};
	static_assert(std::extent_v<decltype(periodWeights)> == std::size(PeriodNames));
	auto weightOf = [&](const TimeOfDayEntry& entry) { return entry.period >= 0 ? periodWeights[entry.period] : 0.0f; };
	const bool interior = cd.eInteriorFactor > 0.0f;

	for (const auto& group : timeOfDayGroups) {
		if (interior && group.exteriorWeather)
			continue;

		float totalWeight = 0.0f;
		for (const auto& entry : group.entries)
			totalWeight += weightOf(entry);
		if (totalWeight <= 0.0f)
			continue;

		float result[4] = {};
		for (const auto& entry : group.entries) {
			const float weight = weightOf(entry) / totalWeight;
			const auto& uiVar = uiVariables[entry.index];
			if (group.components == 1)
				result[0] += uiVar.floatValue * weight;
			else
				for (int c = 0; c < group.components; ++c)
					result[c] += uiVar.vectorValue[c] * weight;
		}
		if (group.components == 1)
			group.baseVariable->AsScalar()->SetFloat(result[0]);
		else
			group.baseVariable->AsVector()->SetFloatVector(result);
	}
}

// Weather blending

/** @brief True when the preset's per-weather overrides are active. */
static bool IsMultipleWeathersEnabled()
{
	return SettingManager::GetSingleton().GetValue<bool>(EffectManager::GetSingleton().ids.enableMultipleWeathers);
}

void ExtendedEffect::LoadWeatherData()
{
	weatherData.clear();
	dirtyWeatherFiles.clear();

	std::string section = GetName();
	std::transform(section.begin(), section.end(), section.begin(), ::toupper);

	auto& weatherManager = WeatherManager::GetSingleton();
	const auto& weatherEntries = weatherManager.GetWeatherEntries();

	for (const auto& [key, entry] : weatherEntries) {
		std::filesystem::path filePath = PresetManager::GetSingleton().GetENBSeriesPath() / entry.fileName;
		// FO4: the user can have saved values for a weather file the author did not ship.
		const auto& overrides = PresetManager::GetSingleton().GetOverrides();
		if (!std::filesystem::exists(filePath) && !overrides.Has(filePath, section))
			continue;

		const PresetIni file(filePath);

		WeatherValues values;
		for (const auto& uiVar : uiVariables) {
			if (uiVar.isLabel)
				continue;
			if (!uiVar.effectVariable && !uiVar.isDefine)
				continue;
			if (!IsWeatherSeparated(uiVar))
				continue;

			std::string iniKey = GetVariableIniKey(uiVar);
			if (iniKey.empty())
				continue;

			const auto& alias = uiVar.hasRootAlias ? uiVar.displayName : uiVar.legacyKey;
			auto readValue = [&](const std::string& suffix) {
				const auto key = iniKey + suffix;
				char buffer[1024];
				auto read = [&](const std::string& address, const char* fallback) {
					return overrides.ReadString(section.c_str(), address.c_str(), fallback, buffer, sizeof(buffer), file);
				};
				if (!read(key, "")) {
					// Only a missing key returns the non-empty default. An empty override blocks the alias.
					if (alias.empty() || !read(key, "1") || !read(alias + suffix, ""))
						return;
				}
				values[key] = buffer;
			};
			if (IsPerComponentVector(uiVar)) {
				for (int c = 0; c < GetComponentCount(uiVar.type); ++c)
					readValue(kComponentSuffixes[c]);
			} else {
				readValue("");
			}
		}

		if (!values.empty()) {
			for (uint32_t weatherID : entry.weatherIDs)
				weatherData[weatherID] = values;
		}
	}

	if (!weatherData.empty())
		L->info("[ExtendedEffect] Loaded weather data for '{}' ({} weathers)", GetName(), weatherData.size());

	RebuildWeatherCaches();
	RebuildTimeOfDayGroups();
}

void ExtendedEffect::RebuildWeatherCaches()
{
	weatherVarSlots.clear();
	weatherSlotOfVariable.assign(uiVariables.size(), -1);
	parsedWeatherData.clear();

	for (size_t i = 0; i < uiVariables.size(); ++i) {
		const auto& uiVar = uiVariables[i];
		if (uiVar.isLabel || uiVar.isPatched)
			continue;
		if (!uiVar.effectVariable && !uiVar.isDefine)
			continue;
		if (!IsWeatherSeparated(uiVar))
			continue;
		if (uiVar.type != UIVariableType::Float && uiVar.type != UIVariableType::Float2 && uiVar.type != UIVariableType::Float3 && uiVar.type != UIVariableType::Float4)
			continue;

		std::string iniKey = GetVariableIniKey(uiVar);
		if (iniKey.empty())
			continue;

		weatherSlotOfVariable[i] = static_cast<int>(weatherVarSlots.size());
		weatherVarSlots.push_back({ i, std::move(iniKey), GetComponentCount(uiVar.type), IsPerComponentVector(uiVar), uiVar.separation == "ExteriorWeather" });
	}

	for (const auto& [weatherID, values] : weatherData) {
		auto& parsed = parsedWeatherData[weatherID];
		parsed.resize(weatherVarSlots.size());
		for (size_t slotIndex = 0; slotIndex < weatherVarSlots.size(); ++slotIndex)
			ParseWeatherValue(values, weatherVarSlots[slotIndex], parsed[slotIndex]);
	}
}

void ExtendedEffect::ParseWeatherValue(const WeatherValues& values, const WeatherVarSlot& slot, ParsedWeatherValue& out)
{
	out = {};

	auto parseComponent = [&](const std::string& text, int component) {
		try {
			const float value = std::stof(text);
			if (!std::isfinite(value))
				return;
			out.values[component] = value;
			out.definedMask |= static_cast<uint8_t>(1u << component);
		} catch (...) {
		}
	};

	if (slot.perComponent) {
		for (int c = 0; c < slot.components; ++c) {
			if (auto it = values.find(slot.iniKey + kComponentSuffixes[c]); it != values.end())
				parseComponent(it->second, c);
		}
		return;
	}

	auto it = values.find(slot.iniKey);
	if (it == values.end())
		return;
	std::stringstream ss(it->second);
	std::string item;
	for (int c = 0; c < slot.components && std::getline(ss, item, ','); ++c)
		parseComponent(item, c);
}

WeatherManager::WeatherEntry* ExtendedEffect::WeatherEntryForEdit(size_t index, uint32_t weatherID) const
{
	const auto& uiVar = uiVariables[index];
	// Must match ApplyWeatherBlending: with weather overrides off, edits belong to the base value
	const bool exteriorWeatherIndoors = uiVar.separation == "ExteriorWeather" && EffectManager::GetSingleton().GetCommonData().eInteriorFactor > 0.0f;
	const bool usesWeather = IsWeatherSeparated(uiVar) && IsMultipleWeathersEnabled() && !exteriorWeatherIndoors;
	return usesWeather ? WeatherManager::GetSingleton().FindWeatherEntry(weatherID) : nullptr;
}

const std::string* ExtendedEffect::GetWeatherValue(std::span<const uint32_t> weatherIDs, const std::string& iniKey) const
{
	for (uint32_t weatherID : weatherIDs) {
		if (const auto it = weatherData.find(weatherID); it != weatherData.end()) {
			const auto valueIt = it->second.find(iniKey);
			return valueIt != it->second.end() ? &valueIt->second : nullptr;
		}
	}
	return nullptr;
}

void ExtendedEffect::SetWeatherValue(std::span<const uint32_t> weatherIDs, const std::string& iniKey, const std::string* value)
{
	for (uint32_t weatherID : weatherIDs) {
		if (value)
			weatherData[weatherID][iniKey] = *value;
		else if (const auto it = weatherData.find(weatherID); it != weatherData.end())
			it->second.erase(iniKey);
	}
}

ExtendedEffect::WeatherBlend ExtendedEffect::CurrentWeatherBlend() const
{
	const auto& manager = EffectManager::GetSingleton();
	const auto& common = manager.GetCommonData();
	WeatherBlend blend;
	blend.interior = common.eInteriorFactor > 0.0f;
	blend.factor = common.weather[2];
	if (!parsedWeatherData.empty() && IsMultipleWeathersEnabled()) {
		if (auto it = parsedWeatherData.find(manager.currentWeatherID); it != parsedWeatherData.end())
			blend.current = &it->second;
		if (auto it = parsedWeatherData.find(manager.previousWeatherID); it != parsedWeatherData.end())
			blend.previous = &it->second;
	}
	assert(!blend.current || blend.current->size() == weatherVarSlots.size());
	assert(!blend.previous || blend.previous->size() == weatherVarSlots.size());
	return blend;
}

float ExtendedEffect::BlendedComponent(const WeatherBlend& blend, size_t slotIndex, int component) const
{
	const auto& slot = weatherVarSlots[slotIndex];
	const auto& uiVar = uiVariables[slot.index];
	const float base = slot.components == 1 ? uiVar.baseFloatValue : uiVar.baseVectorValue[component];
	if (blend.interior && slot.exteriorWeather)
		return base;

	// An absent or unparsable component takes its base value.
	const auto pick = [&](const std::vector<ParsedWeatherValue>* values) {
		return values && ((*values)[slotIndex].definedMask & (1u << component)) ? (*values)[slotIndex].values[component] : base;
	};
	const float last = pick(blend.previous);
	return last + blend.factor * (pick(blend.current) - last);
}

void ExtendedEffect::ApplyWeatherBlending()
{
	if (weatherVarSlots.empty())
		return;
	const auto blend = CurrentWeatherBlend();
	for (size_t slotIndex = 0; slotIndex < weatherVarSlots.size(); ++slotIndex) {
		const auto& slot = weatherVarSlots[slotIndex];
		auto& uiVar = uiVariables[slot.index];
		float* blended = slot.components == 1 ? &uiVar.floatValue : uiVar.vectorValue;
		for (int c = 0; c < slot.components; ++c)
			blended[c] = BlendedComponent(blend, slotIndex, c);

		if (!uiVar.effectVariable)
			continue;
		if (slot.components == 1)
			uiVar.effectVariable->AsScalar()->SetFloat(uiVar.floatValue);
		else
			uiVar.effectVariable->AsVector()->SetFloatVector(uiVar.vectorValue);
	}
}

void ExtendedEffect::SyncWeatherVarFromUI(size_t index, uint32_t weatherID)
{
	if (index >= uiVariables.size())
		return;

	auto& uiVar = uiVariables[index];
	const bool isVector = uiVar.type == UIVariableType::Float2 || uiVar.type == UIVariableType::Float3 || uiVar.type == UIVariableType::Float4;
	if (uiVar.type != UIVariableType::Float && !isVector)
		return;

	auto* entry = WeatherEntryForEdit(index, weatherID);
	std::string iniKey = GetVariableIniKey(uiVar);
	if (!entry || iniKey.empty()) {
		CaptureBaseValue(uiVar);
		return;
	}

	std::vector<std::pair<std::string, std::string>> updates;
	if (uiVar.type == UIVariableType::Float) {
		updates.emplace_back(iniKey, Effects11Util::Ini::FormatFloat(uiVar.floatValue));
	} else {
		int comps = GetComponentCount(uiVar.type);
		if (IsPerComponentVector(uiVar)) {
			for (int c = 0; c < comps; ++c)
				updates.emplace_back(iniKey + kComponentSuffixes[c], Effects11Util::Ini::FormatFloat(uiVar.vectorValue[c]));
		} else {
			updates.emplace_back(iniKey, Effects11Util::Ini::FormatFloatList({ uiVar.vectorValue, static_cast<size_t>(comps) }));
		}
	}

	// Empty when the effect failed to load, since LoadWeatherData only runs on compiled effects
	const int slotIndex = index < weatherSlotOfVariable.size() ? weatherSlotOfVariable[index] : -1;

	// FO4: several weather groups can name the same file.
	for (uint32_t linkedID : WeatherManager::GetSingleton().GetWeathersSharingFile(*entry)) {
		auto& values = weatherData[linkedID];
		for (const auto& [key, value] : updates)
			values[key] = value;

		if (slotIndex >= 0) {
			auto& parsed = parsedWeatherData[linkedID];
			parsed.resize(weatherVarSlots.size());
			ParseWeatherValue(values, weatherVarSlots[slotIndex], parsed[slotIndex]);
		}
	}

	auto& dirtyKeys = dirtyWeatherFiles[entry->fileName];
	for (const auto& [key, value] : updates)
		dirtyKeys[key] = weatherID;
}

bool ExtendedEffect::SaveWeatherOverrides()
{
	assert(!Overlays::Manager::GetSingleton().IsApplied() && "save inside Overlays::Manager::RemovedScope");
	if (dirtyWeatherFiles.empty())
		return true;

	std::string section = GetName();
	std::transform(section.begin(), section.end(), section.begin(), ::toupper);

	// FO4: weather values the user edits go to the preset's overrides, never into the author's weather files.
	auto& overrides = PresetManager::GetSingleton().GetOverrides();
	// A file with a failed write stays dirty, so the next save retries it
	std::erase_if(dirtyWeatherFiles, [&](const auto& a_file) {
		const auto& [fileName, dirtyKeys] = a_file;
		std::filesystem::path filePath = PresetManager::GetSingleton().GetENBSeriesPath() / fileName;
		std::vector<PresetEdit> edits;
		for (const auto& [key, sourceWeatherID] : dirtyKeys) {
			auto valuesIt = weatherData.find(sourceWeatherID);
			if (valuesIt == weatherData.end())
				continue;
			auto it = valuesIt->second.find(key);
			if (it != valuesIt->second.end())
				edits.emplace_back(section, key, it->second);
		}
		const bool written = overrides.Save(filePath, edits);
		if (written)
			L->info("[EFFECTS11] Saved {} weather override(s) to '{}' for effect '{}'", dirtyKeys.size(), Util::PathHelpers::ToUtf8(filePath), GetName());
		return written;
	});
	return dirtyWeatherFiles.empty();
}
#endif
