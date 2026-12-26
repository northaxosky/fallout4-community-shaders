#include "ExtendedEffect.h"

#ifdef ENABLE_ENB_EXTENDER

#	include <cmath>
#	include <sstream>

#	include "../EffectManager.h"
#	include "../Editor/Effects11Editor.h"
#	include "../Editor/OverlayPanel.h"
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
	blend.factor = Effects11Editor::GetSingleton().IsOpen() ? (common.weather[2] > 0.5f ? 1.0f : 0.0f) : common.weather[2];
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
		bool written = true;
		for (const auto& [key, sourceWeatherID] : dirtyKeys) {
			auto valuesIt = weatherData.find(sourceWeatherID);
			if (valuesIt == weatherData.end())
				continue;
			auto it = valuesIt->second.find(key);
			if (it != valuesIt->second.end() && !overrides.WriteString(section.c_str(), key.c_str(), it->second.c_str(), filePath)) {
				L->warn("[EFFECTS11] Failed to write key '{}' to weather file '{}'", key, Util::PathHelpers::ToUtf8(filePath));
				written = false;
			}
		}
		written &= overrides.Save();
		if (written)
			L->info("[EFFECTS11] Saved {} weather override(s) to '{}' for effect '{}'", dirtyKeys.size(), Util::PathHelpers::ToUtf8(filePath), GetName());
		return written;
	});
	return dirtyWeatherFiles.empty();
}

// Rendering

#	include <format>

#	include "../ENBExtender.h"
#	include "../Editor/EditorWidgets.h"
#	include "../UITree.h"
#	include "Utils/UI.h"

// FO4: no translation layer and no local ImGui; strings are the English literals and widgets go through DearModdingUI.
#	include <DearModdingUI/UI/Colors.h>

namespace
{
	float SafeStofLocal(const std::string& s, float fallback = 0.0f)
	{
		return ENBExtender::SafeStof(s, fallback);
	}

	bool EvaluateCondition(const std::string& condStr, float boundValue)
	{
		if (condStr.empty())
			return boundValue != 0.0f;
		size_t valueStart = 0;
		if (condStr.size() >= 2 && !std::isdigit(static_cast<unsigned char>(condStr[1])) && condStr[1] != '-')
			valueStart = 2;
		else if (condStr[0] == '<' || condStr[0] == '>')
			valueStart = 1;
		else
			return boundValue != 0.0f;
		float cmp = SafeStofLocal(condStr.substr(valueStart));
		char c0 = condStr[0], c1 = (condStr.size() >= 2) ? condStr[1] : '\0';
		if (c0 == '=' && c1 == '=')
			return boundValue == cmp;
		if (c0 == '!' && c1 == '=')
			return boundValue != cmp;
		if (c0 == '<' && c1 == '=')
			return boundValue <= cmp;
		if (c0 == '>' && c1 == '=')
			return boundValue >= cmp;
		if (c0 == '=' && c1 == '<')
			return boundValue <= cmp;
		if (c0 == '=' && c1 == '>')
			return boundValue >= cmp;
		if (c0 == '<')
			return boundValue < cmp;
		if (c0 == '>')
			return boundValue > cmp;
		return false;
	}

	using FileUniqueNameMap = std::unordered_map<std::string, std::unordered_map<std::string, UITree::VarRef>>;

	std::pair<bool, bool> EvaluateBinding(const Effect::UIVariable& var,
		const std::unordered_map<std::string, UITree::VarRef>& uniqueNameMap,
		const FileUniqueNameMap& fileUniqueNameMap)
	{
		bool visible = true, readOnly = var.isReadOnly;
		if (var.uiBindings.empty())
			return { visible, readOnly };

		for (const auto& binding : var.uiBindings) {
			const UITree::VarRef* boundRef = nullptr;
			if (!binding.file.empty()) {
				auto fileIt = fileUniqueNameMap.find(binding.file);
				if (fileIt != fileUniqueNameMap.end()) {
					auto varIt = fileIt->second.find(binding.target);
					if (varIt != fileIt->second.end())
						boundRef = &varIt->second;
				}
			} else {
				auto it = uniqueNameMap.find(binding.target);
				if (it != uniqueNameMap.end())
					boundRef = &it->second;
			}

			if (!boundRef)
				continue;

			const auto& bv = boundRef->effect->uiVariables[boundRef->index];
			float val = 0.0f;
			switch (bv.type) {
			case Effect::UIVariableType::Float:
				val = bv.floatValue;
				break;
			case Effect::UIVariableType::Int:
				val = static_cast<float>(bv.intValue);
				break;
			case Effect::UIVariableType::Bool:
				val = bv.boolValue ? 1.0f : 0.0f;
				break;
			default:
				break;
			}

			bool cond = EvaluateCondition(binding.condition, val);
			if (binding.inverted)
				cond = !cond;

			std::string prop = binding.property;
			std::transform(prop.begin(), prop.end(), prop.begin(), ::tolower);
			if (prop == "hidden") {
				if (cond)
					visible = false;
			} else if (prop == "visible") {
				if (!cond)
					visible = false;
			} else if (prop == "readonly") {
				if (cond)
					readOnly = true;
			} else if (prop == "readwrite") {
				if (!cond)
					readOnly = true;
			} else {
				if (!cond)
					visible = false;
			}
		}

		return { visible, readOnly };
	}

	bool IsVarVisible(const Effect::UIVariable& uiVar)
	{
		return !uiVar.displayName.empty() && !uiVar.isHidden;
	}

	/** @brief A parameter the user changed this frame, with its value from before the change. */
	struct ChangedVar
	{
		Effect* effect = nullptr;
		size_t index = 0;
		Overlays::OverlayValue before;
	};

	struct RenderContext
	{
		std::unordered_map<std::string, UITree::VarRef>& uniqueNameMap;
		FileUniqueNameMap& fileUniqueNameMap;
		std::unordered_set<Effect*>& changedEffects;
		std::vector<ChangedVar>& changedVars;
		UITree::MetaMap& meta;
		UITree::ViewOptions& view;
		bool performanceMode = false;
		int tableCounter = 0;

		bool BeginVarTable()
		{
			std::string tableId = "##ut_" + std::to_string(tableCounter++);
			return Effects11UI::BeginPropertyTable(tableId.c_str());
		}

		bool Filtering() const { return !view.filter.empty(); }
	};

	bool MatchesFilter(const Effect::UIVariable& uiVar, const RenderContext& ctx)
	{
		return !ctx.Filtering() ||
		       Effects11UI::ContainsNoCase(uiVar.displayName, ctx.view.filter) ||
		       Effects11UI::ContainsNoCase(uiVar.name, ctx.view.filter);
	}

	bool IsPeriodShown(const Effect::UIVariable& uiVar, const RenderContext& ctx)
	{
		return uiVar.timePeriod.empty() || !ctx.view.showPeriod || ctx.view.showPeriod(uiVar.timePeriod);
	}

	std::string_view GroupDisplayName(const UITree::GroupNode& node, const UITree::MetaMap& meta)
	{
		auto it = meta.find(node.fullPath);
		if (it != meta.end() && !it->second.displayName.empty())
			return it->second.displayName;
		return node.name;
	}

	bool GroupMatches(const UITree::GroupNode& node, const RenderContext& ctx)
	{
		return ctx.Filtering() && Effects11UI::ContainsNoCase(GroupDisplayName(node, ctx.meta), ctx.view.filter);
	}

	bool IsColorVector(const Effect::UIVariable& uiVar)
	{
		return uiVar.widgetType == Effect::UIWidgetType::Color &&
		       (uiVar.type == Effect::UIVariableType::Float3 || uiVar.type == Effect::UIVariableType::Float4);
	}

	int ComponentCount(const Effect::UIVariable& uiVar)
	{
		switch (uiVar.type) {
		case Effect::UIVariableType::Float2:
			return 2;
		case Effect::UIVariableType::Float3:
			return 3;
		case Effect::UIVariableType::Float4:
			return 4;
		default:
			return 1;
		}
	}

	std::string FormatVector(const float* a_values, int a_count)
	{
		std::string text = "(";
		for (int i = 0; i < a_count; ++i) {
			if (i > 0)
				text += ", ";
			text += std::format("{:.3f}", a_values[i]);
		}
		return text + ")";
	}

	std::string FormatDefault(const Effect::UIVariable& uiVar)
	{
		switch (uiVar.type) {
		case Effect::UIVariableType::Float:
			return std::format("{:.3f}", uiVar.defaultFloatValue);
		case Effect::UIVariableType::Int:
			{
				const bool quality = uiVar.widgetType == Effect::UIWidgetType::Quality;
				const int item = quality ? uiVar.defaultIntValue + 1 : uiVar.defaultIntValue;
				if (!uiVar.dropdownItems.empty() && item >= 0 && item < static_cast<int>(uiVar.dropdownItems.size()))
					return uiVar.dropdownItems[item];
				return std::to_string(uiVar.defaultIntValue);
			}
		case Effect::UIVariableType::Bool:
			return uiVar.defaultBoolValue ? "On" : "Off";
		default:
			return FormatVector(uiVar.defaultVectorValue, ComponentCount(uiVar));
		}
	}

	const char* WeatherSeparatedTooltip()
	{
		return "Weather-separated: each weather file keeps its own value.\n"
			   "Edits change the value of the current weather.";
	}

	const char* CompileTimeTooltip()
	{
		return "Compile-time option: save, then click Reload Shaders to apply it.";
	}

	void DrawParameterTooltip(const Effect::UIVariable& uiVar, const Overlays::RowInfo* overlayRow)
	{
		if (!dmui::ui::BeginTooltip())
			return;
		dmui::ui::PushTextWrapPos(dmui::ui::GetFontSize() * Effects11UI::kTooltipWrapEm);
		dmui::ui::TextUnformatted(uiVar.displayName.c_str());
		Util::TextUnformattedDisabled(uiVar.name.c_str());

		const bool isDropdown = uiVar.type == Effect::UIVariableType::Int && !uiVar.dropdownItems.empty();
		if (uiVar.type == Effect::UIVariableType::Int && !isDropdown)
			dmui::ui::Text("%s %d - %d", "Range:", uiVar.intMin, uiVar.intMax);
		else if (uiVar.type != Effect::UIVariableType::Int && uiVar.type != Effect::UIVariableType::Bool && !IsColorVector(uiVar))
			dmui::ui::Text("%s %.3f - %.3f", "Range:", uiVar.floatMin, uiVar.floatMax);
		if (uiVar.hasDefaultValue)
			dmui::ui::Text("%s %s", "Shader default:", FormatDefault(uiVar).c_str());

		if (Effect::IsWeatherSeparated(uiVar))
			Util::Text::WrappedInfo("%s", WeatherSeparatedTooltip());
		if (uiVar.isDefine)
			Util::Text::WrappedWarning("%s", CompileTimeTooltip());
		if (overlayRow)
			OverlayPanel::DrawRowTooltip(*overlayRow);
		// FO4: the context menu opens from the row's button, not a right-click.
		Util::TextUnformattedDisabled("Use the ... button for reset, copy and paste.");
		dmui::ui::PopTextWrapPos();
		dmui::ui::EndTooltip();
	}

	/** @return True when a menu action changed the value. */
	bool DrawParameterContextMenu(Effect::UIVariable& uiVar)
	{
		// FO4: DearModdingUI has no BeginPopupContextItem or MenuItem; the popup is opened by the row's
		// Effects11UI::ContextButton and its entries are Selectables, disabled by their flag.
		if (!dmui::ui::BeginPopup("##ctx"))
			return false;

		bool changed = false;
		if (uiVar.hasDefaultValue) {
			const std::string label = std::format("{} ({})", "Reset to shader default", FormatDefault(uiVar));
			if (dmui::ui::Selectable(label.c_str()))
				changed = Effect::RestoreDefaultValue(uiVar);
		}

		if (uiVar.type == Effect::UIVariableType::Float) {
			dmui::ui::Separator();
			if (dmui::ui::Selectable("Copy"))
				Effects11UI::Clipboard::SetFloat(uiVar.floatValue);
			if (dmui::ui::Selectable("Paste", false, Effects11UI::Clipboard::HasFloat() ? dmui::ui::SelectableFlags::kNone : dmui::ui::SelectableFlags::kDisabled)) {
				uiVar.floatValue = std::clamp(Effects11UI::Clipboard::GetFloat(), uiVar.floatMin, uiVar.floatMax);
				changed = true;
			}
		} else if (IsColorVector(uiVar)) {
			dmui::ui::Separator();
			if (dmui::ui::Selectable("Copy"))
				Effects11UI::Clipboard::SetColor(uiVar.vectorValue);
			if (dmui::ui::Selectable("Paste", false, Effects11UI::Clipboard::HasColor() ? dmui::ui::SelectableFlags::kNone : dmui::ui::SelectableFlags::kDisabled)) {
				Effects11UI::Clipboard::GetColor(uiVar.vectorValue);
				for (int i = 0; i < Effects11UI::Clipboard::kColorComponents; ++i)
					uiVar.vectorValue[i] = std::clamp(uiVar.vectorValue[i], uiVar.floatMin, uiVar.floatMax);
				changed = true;
			}
		}

		if (!uiVar.hasDefaultValue && uiVar.type != Effect::UIVariableType::Float && !IsColorVector(uiVar))
			Util::TextUnformattedDisabled("No actions for this parameter");

		dmui::ui::EndPopup();
		return changed;
	}

	void RenderWidget(UITree::VarRef& ref, bool readOnly, RenderContext& ctx)
	{
		auto& uiVar = ref.effect->uiVariables[ref.index];
		dmui::ui::PushID(ref.effect);
		dmui::ui::PushID(ref.index);

		Effects11UI::LabelBadge badge;
		if (uiVar.isDefine)
			badge = { "reload", Util::Colors::GetWarning(), CompileTimeTooltip() };
		else if (Effect::IsWeatherSeparated(uiVar))
			badge = { "W", Util::Colors::GetInfo(), WeatherSeparatedTooltip() };
		const auto* overlayRow = ctx.view.overlayRow ? ctx.view.overlayRow(*ref.effect, static_cast<size_t>(ref.index)) : nullptr;
		readOnly = readOnly || ctx.view.allLocked || (overlayRow && overlayRow->locked);
		const std::string overlaidLabel = overlayRow ? uiVar.displayName + OverlayPanel::kOverlaidSuffix : std::string();
		const bool labelHovered = Effects11UI::PropertyLabel(overlayRow ? overlaidLabel.c_str() : uiVar.displayName.c_str(), readOnly, badge);
		const auto before = Overlays::ReadVariableValue(uiVar, false);

		dmui::ui::BeginDisabled(readOnly);
		Effects11UI::ContextButton("##ctx");
		bool changed = false;
		switch (uiVar.type) {
		case Effect::UIVariableType::Float:
			changed = Effects11UI::FloatValue("##v", &uiVar.floatValue, uiVar.floatMin, uiVar.floatMax);
			break;
		case Effect::UIVariableType::Int:
			if ((uiVar.widgetType == Effect::UIWidgetType::Dropdown || uiVar.widgetType == Effect::UIWidgetType::Quality) && !uiVar.dropdownItems.empty()) {
				const bool quality = uiVar.widgetType == Effect::UIWidgetType::Quality;
				const int selected = quality ? uiVar.intValue + 1 : uiVar.intValue;
				const char* preview = (selected >= 0 && selected < static_cast<int>(uiVar.dropdownItems.size())) ? uiVar.dropdownItems[selected].c_str() : "";
				if (dmui::ui::BeginCombo("##v", preview)) {
					for (int j = 0; j < static_cast<int>(uiVar.dropdownItems.size()); ++j) {
						const int value = quality ? j - 1 : j;
						if (Util::Selectable(uiVar.dropdownItems[j].c_str(), uiVar.intValue == value)) {
							uiVar.intValue = value;
							changed = true;
						}
						if (uiVar.intValue == value)
							dmui::ui::SetItemDefaultFocus();
					}
					dmui::ui::EndCombo();
				}
			} else {
				changed = Effects11UI::IntValue("##v", &uiVar.intValue, uiVar.intMin, uiVar.intMax);
			}
			break;
		case Effect::UIVariableType::Bool:
			changed = dmui::ui::Checkbox("##v", &uiVar.boolValue);
			break;
		case Effect::UIVariableType::Float2:
			changed = Effects11UI::FloatNValue("##v", uiVar.vectorValue, 2, uiVar.floatMin, uiVar.floatMax);
			break;
		case Effect::UIVariableType::Float3:
		case Effect::UIVariableType::Float4:
			if (IsColorVector(uiVar)) {
				changed = Effects11UI::ColorValue("##v", uiVar.vectorValue, ComponentCount(uiVar), uiVar.floatMax > 1.0f);
			} else if (uiVar.widgetType == Effect::UIWidgetType::Vector && uiVar.type == Effect::UIVariableType::Float3) {
				changed = Effects11UI::FloatNValue("##v", uiVar.vectorValue, 3, -1.0f, 1.0f);
			} else {
				changed = Effects11UI::FloatNValue("##v", uiVar.vectorValue, ComponentCount(uiVar), uiVar.floatMin, uiVar.floatMax);
			}
			break;
		}

		if (!readOnly)
			changed |= DrawParameterContextMenu(uiVar);
		dmui::ui::EndDisabled();

		if (labelHovered)
			DrawParameterTooltip(uiVar, overlayRow);

		if (changed) {
			ctx.changedEffects.insert(ref.effect);
			ctx.changedVars.push_back({ ref.effect, static_cast<size_t>(ref.index), before });
			ctx.view.changed = true;
			if (uiVar.isDefine)
				ctx.view.compileTimeChanged = true;
		}

		dmui::ui::PopID();
		dmui::ui::PopID();
	}

	bool RenderVar(UITree::VarRef& ref, bool& inTable, bool ancestorMatched, RenderContext& ctx)
	{
		auto& uiVar = ref.effect->uiVariables[ref.index];

		if (!IsVarVisible(uiVar))
			return false;
		if (ctx.performanceMode && !uiVar.ignorePerfMode)
			return false;
		if (!IsPeriodShown(uiVar, ctx))
			return false;
		if (uiVar.isLabel ? ctx.Filtering() : !(ancestorMatched || MatchesFilter(uiVar, ctx)))
			return false;

		auto [bindVisible, bindReadOnly] = EvaluateBinding(uiVar, ctx.uniqueNameMap, ctx.fileUniqueNameMap);
		if (!bindVisible)
			return false;

		if (uiVar.isLabel) {
			if (inTable) {
				Effects11UI::EndPropertyTable();
				inTable = false;
			}
			// FO4: F4CS has no menu theme; Util::Colors gives the DearModdingUI theme's disabled colour.
			if (uiVar.isReadOnly)
				dmui::ui::PushStyleColor(dmui::ui::Color::kText, Util::Colors::GetDisabled());
			dmui::ui::TextWrapped("%s", uiVar.displayName.c_str());
			if (uiVar.isReadOnly)
				dmui::ui::PopStyleColor();
		} else {
			if (!inTable) {
				if (!ctx.BeginVarTable())
					return false;
				inTable = true;
			}
			RenderWidget(ref, bindReadOnly, ctx);
			ctx.view.drawn++;
		}
		return true;
	}

	void RenderTechniqueDropdown(Effect* effect, RenderContext& ctx, bool ancestorMatched)
	{
		if (ctx.Filtering() && !ancestorMatched && !Effects11UI::ContainsNoCase(effect->techniqueDropdown.name, ctx.view.filter))
			return;

		dmui::ui::PushID(effect);
		if (Effects11UI::BeginPropertyTable("##technique")) {
			const bool hovered = Effects11UI::PropertyLabel(effect->techniqueDropdown.name.c_str());
			const char* current = effect->uiTechniques[effect->selectedTechniqueIndex].displayName.c_str();
			if (dmui::ui::BeginCombo("##technique", current)) {
				for (uint32_t i = 0; i < effect->uiTechniques.size(); ++i) {
					dmui::ui::PushID(static_cast<int>(i));
					if (Util::Selectable(effect->uiTechniques[i].displayName.c_str(), effect->selectedTechniqueIndex == i)) {
						effect->selectedTechniqueIndex = i;
						ctx.changedEffects.insert(effect);
						ctx.view.changed = true;
					}
					if (effect->selectedTechniqueIndex == i)
						dmui::ui::SetItemDefaultFocus();
					dmui::ui::PopID();
				}
				dmui::ui::EndCombo();
			}
			Effects11UI::EndPropertyTable();
			if (hovered)
				dmui::ui::SetTooltip("%s", "Selects which technique of this shader file runs.");
			ctx.view.drawn++;
		}
		dmui::ui::PopID();
	}

	bool HasVisibleContent(const UITree::GroupNode& node, const RenderContext& ctx, bool ancestorMatched)
	{
		for (auto& item : node.items) {
			if (item.type == UITree::Item::Type::Variable) {
				auto& uiVar = item.var.effect->uiVariables[item.var.index];
				if (!IsVarVisible(uiVar) || !IsPeriodShown(uiVar, ctx))
					continue;
				if (uiVar.isLabel ? !ctx.Filtering() : (ancestorMatched || MatchesFilter(uiVar, ctx)))
					return true;
			} else if (item.type == UITree::Item::Type::Group && item.group) {
				if (HasVisibleContent(*item.group, ctx, ancestorMatched || GroupMatches(*item.group, ctx)))
					return true;
			}
		}
		return false;
	}

	void RenderGroupNode(UITree::GroupNode& node, RenderContext& ctx,
		const std::vector<std::pair<Effect*, std::string>>& techDropdowns, bool ancestorMatched)
	{
		for (auto& [effect, group] : techDropdowns)
			if (!group.empty() && group == node.fullPath && !effect->techniqueDropdown.topLevel)
				RenderTechniqueDropdown(effect, ctx, ancestorMatched);

		bool inTable = false;
		bool lastWasSeparator = false;

		for (auto& item : node.items) {
			switch (item.type) {
			case UITree::Item::Type::Variable:
				if (RenderVar(item.var, inTable, ancestorMatched, ctx))
					lastWasSeparator = false;
				break;

			case UITree::Item::Type::Separator:
				if (ctx.Filtering())
					break;
				if (!lastWasSeparator) {
					if (inTable) {
						Effects11UI::EndPropertyTable();
						inTable = false;
					}
					dmui::ui::Separator();
					lastWasSeparator = true;
				}
				break;

			case UITree::Item::Type::Group:
				{
					if (!item.group)
						break;
					const bool groupMatched = ancestorMatched || GroupMatches(*item.group, ctx);
					if (!HasVisibleContent(*item.group, ctx, groupMatched))
						break;
					if (inTable) {
						Effects11UI::EndPropertyTable();
						inTable = false;
					}
					lastWasSeparator = false;

					// FO4: DearModdingUI has no TreeNodeEx, TreePop or SetNextItemOpen. A collapsing header, which already
					// spans the width, with indented content is the node, and a search draws it whatever the header's state.
					dmui::ui::TreeNodeFlags flags = dmui::ui::TreeNodeFlags::kNone;
					auto metaIt = ctx.meta.find(item.group->fullPath);
					if (metaIt != ctx.meta.end() && metaIt->second.defaultOpen)
						flags |= dmui::ui::TreeNodeFlags::kDefaultOpen;

					const std::string label = std::format("{}###ugrp_{}", GroupDisplayName(*item.group, ctx.meta), item.group->fullPath);
					if (dmui::ui::CollapsingHeader(label.c_str(), flags) || ctx.Filtering()) {
						dmui::ui::Indent();
						RenderGroupNode(*item.group, ctx, techDropdowns, groupMatched);
						dmui::ui::Unindent();
					}
				}
				break;
			}
		}

		if (inTable)
			Effects11UI::EndPropertyTable();
	}
}

void ExtendedEffect::RenderImGui()
{
	Effect* self = this;
	RenderMergedUI({ &self, 1 });
}

void ExtendedEffect::RenderMergedUI(std::span<Effect*> effects, UITree::FilterMode filter, UITree::ViewOptions* options)
{
	UITree::ViewOptions defaultView;
	UITree::ViewOptions& view = options ? *options : defaultView;

	UITree::Tree tree;
	tree.Build(effects, filter);

	std::vector<std::pair<Effect*, std::string>> techDropdowns;
	for (auto* effect : effects) {
		if (!effect->IsCompiled() || effect->uiTechniques.size() <= 1 || !effect->techniqueDropdown.visible)
			continue;
		techDropdowns.push_back({ effect, effect->techniqueDropdown.group });
		if (!effect->techniqueDropdown.group.empty()) {
			auto [it, inserted] = tree.meta.try_emplace(effect->techniqueDropdown.group);
			if (inserted) {
				it->second.displayName = effect->techniqueDropdown.groupName;
				it->second.defaultOpen = effect->techniqueDropdown.groupOpen;
				it->second.ordering = effect->techniqueDropdown.ordering;
				it->second.hasOrdering = true;
			}
			UITree::TraverseGroupPath(tree.root, effect->techniqueDropdown.group, tree.meta);
		}
	}

	tree.Sort();

	std::unordered_set<Effect*> changedEffects;
	std::vector<ChangedVar> changedVars;
	RenderContext ctx{ tree.uniqueNameMap, tree.fileUniqueNameMap, changedEffects, changedVars, tree.meta, view,
		EffectManager::GetSingleton().performanceMode };

	if (filter != UITree::FilterMode::TopLevelOnly) {
		for (auto& [effect, group] : techDropdowns)
			if (effect->techniqueDropdown.topLevel || group.empty())
				RenderTechniqueDropdown(effect, ctx, false);
	}

	RenderGroupNode(tree.root, ctx, techDropdowns, false);

	if (!changedEffects.empty()) {
		const uint32_t activeWeatherID = EffectManager::GetSingleton().GetDominantWeatherID();
		for (const auto& changed : changedVars) {
			if (view.takeEdit && view.takeEdit(*changed.effect, changed.index, changed.before))
				continue;
			if (auto* ext = dynamic_cast<ExtendedEffect*>(changed.effect))
				ext->SyncWeatherVarFromUI(changed.index, activeWeatherID);
		}
		for (auto* effect : changedEffects)
			effect->UpdateUIVariables();
		view.changed = true;
	}
}

#endif
