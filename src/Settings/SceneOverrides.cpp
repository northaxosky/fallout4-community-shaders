#include "Settings/SceneOverrides.h"

#include "World/FormKey.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace cs::scene
{
	namespace
	{
		using settings::FieldView;
		using settings::SchemaView;

		constexpr std::array<std::string_view, 7> kSkyFeatures{
			"CloudShadows", "ImageBasedLighting", "ScreenSpaceGI", "ScreenSpaceShadows",
			"Skylighting", "SubsurfaceScattering", "WetnessEffects"
		};

		// Features that interiors may change; locations take these and the sky's.
		constexpr std::array<std::string_view, 5> kInteriorFeatures{
			"ImageBasedLighting", "ScreenSpaceGI", "ScreenSpaceShadows", "SkySync", "SubsurfaceScattering"
		};

		constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kExcluded{ {
			{ "ImageBasedLighting", "DisableInLoadingScreen" },
			// Each recompiles shaders.
			{ "ScreenSpaceGI", "EnableGI" },
			{ "ScreenSpaceGI", "EnableExperimentalSpecularGI" },
			{ "ScreenSpaceGI", "EnableTemporalDenoiser" },
			{ "ScreenSpaceGI", "ResolutionMode" },
			// FO4: capture cost and validation, no part of the look.
			{ "Skylighting", "BatchOccluders" },
			{ "Skylighting", "StillCaptureInterval" },
			{ "Skylighting", "BatchValidationInterval" },
		} };

		template <class T>
		constexpr bool kIsFloatArray = std::same_as<T, settings::Float2> || std::same_as<T, settings::Float3> || std::same_as<T, settings::Color4>;

		constexpr std::string_view SectionOf(Layer a_layer)
		{
			return a_layer == Layer::kWeather ? kSections[0] : kSections[1];
		}

		// The layer of an entry in the scene section.
		Layer SceneLayer(std::string_view a_key)
		{
			return a_key == kInteriorKey                  ? Layer::kInterior :
			       std::ranges::contains(kPeriods, a_key) ? Layer::kTimeOfDay :
			                                                Layer::kLocation;
		}

		Layer LayerOf(std::string_view a_section, std::string_view a_name)
		{
			return a_section == SectionOf(Layer::kWeather) ? Layer::kWeather : SceneLayer(a_name);
		}

		std::string_view PeriodOf(std::string_view a_key)
		{
			const auto separator = a_key.rfind('@');
			const auto period = separator == std::string_view::npos ? a_key : a_key.substr(separator + 1);
			return std::ranges::contains(kPeriods, period) ? period : std::string_view{};
		}

		// The canonical spelling; empty when the layer has no such entry.
		std::string NormalizeKey(Layer a_layer, std::string_view a_key)
		{
			if (a_layer == Layer::kInterior || a_layer == Layer::kTimeOfDay)
				return SceneLayer(a_key) == a_layer ? std::string(a_key) : std::string{};
			const auto period = PeriodOf(a_key);
			if (!period.empty() && period.size() < a_key.size())
				a_key.remove_suffix(period.size() + 1);
			const auto target = engine::NormalizeFormKey(a_key);
			return target.empty() ? target : EntryKey(target, period);
		}

		bool IsInteriorOnly(std::string_view a_feature, std::string_view a_key)
		{
			return a_feature == "SkySync" && a_key != "OverrideSkyNorth" && a_key != "SkyNorthAngle";
		}

		bool Allows(Layer a_layer, std::string_view a_feature, const FieldView& a_field)
		{
			if (a_field.timing != settings::ApplyTiming::kImmediate || std::holds_alternative<settings::StringList>(a_field.defaultValue) ||
				std::ranges::contains(kExcluded, std::pair{ a_feature, std::string_view(a_field.key) }))
				return false;
			const bool sky = std::ranges::contains(kSkyFeatures, a_feature);
			const bool interior = std::ranges::contains(kInteriorFeatures, a_feature);
			switch (a_layer) {
			case Layer::kTimeOfDay:
				return sky && CanBlend(a_field.defaultValue);
			case Layer::kWeather:
				// FO4: IBL's weather switches predate the blend rule; files hold them.
				return sky && (CanBlend(a_field.defaultValue) || a_feature == "ImageBasedLighting");
			case Layer::kInterior:
				return interior;
			default:
				return sky || interior;
			}
		}
	}

	std::string EntryKey(std::string_view a_target, std::string_view a_period)
	{
		std::string key(a_target);
		if (!key.empty() && !a_period.empty())
			key += '@';
		return key.append(a_period);
	}

	std::string CanonicalEntry(std::string_view a_section, std::string_view a_name)
	{
		return NormalizeKey(LayerOf(a_section, a_name), a_name);
	}

	bool CanBlend(const settings::Value& a_value)
	{
		return std::visit([](const auto& a_held) {
			using T = std::remove_cvref_t<decltype(a_held)>;
			return std::floating_point<T> || kIsFloatArray<T>;
		},
			a_value);
	}

	settings::Value Blend(const settings::Value& a_from, const settings::Value& a_to, float a_factor)
	{
		return std::visit([&](const auto& a_first) -> settings::Value {
			using T = std::remove_cvref_t<decltype(a_first)>;
			if constexpr (std::floating_point<T>) {
				if (const auto* last = std::get_if<T>(&a_to))
					return std::lerp(a_first, *last, static_cast<T>(a_factor));
			} else if constexpr (kIsFloatArray<T>) {
				if (const auto* last = std::get_if<T>(&a_to)) {
					auto result = a_first;
					for (std::size_t i = 0; i < result.size(); ++i)
						result[i] = std::lerp(a_first[i], (*last)[i], a_factor);
					return result;
				}
			}
			return a_factor > 0.5f ? a_to : a_from;
		},
			a_from);
	}

	SchemaView Variables(Layer a_layer, std::string_view a_feature, const SchemaView& a_schema)
	{
		SchemaView result;
		std::ranges::copy_if(a_schema, std::back_inserter(result),
			[&](const FieldView& a_field) { return Allows(a_layer, a_feature, a_field); });
		return result;
	}

	SchemaView EntryFields(std::string_view a_section, std::string_view a_feature, const SchemaView& a_schema)
	{
		// Location takes every field that the scene section's other layers do.
		auto fields = Variables(a_section == SectionOf(Layer::kWeather) ? Layer::kWeather : Layer::kLocation, a_feature, a_schema);
		if (fields.empty())
			return fields;
		fields.push_back({
			.key = std::string(kEnabledKey),
			.description = "Apply this entry.",
			.defaultValue = false,
			.read = [](const toml::node& a_node) -> std::expected<settings::Value, std::string> {
				if (const auto* value = a_node.as_boolean())
					return value->get();
				return std::unexpected(std::string(kEnabledKey) + ": expected boolean");
			},
		});
		return fields;
	}

	void Overrides::Bind(std::string_view a_feature, const SchemaView& a_schema)
	{
		const std::scoped_lock lock(_mutex);
		_feature = a_feature;
		for (std::size_t i = 0; i < _layers.size(); ++i)
			_layers[i].variables = Variables(static_cast<Layer>(i), a_feature, a_schema);
	}

	toml::table Overrides::Serialize(const Entry& a_entry)
	{
		toml::table table{ { kEnabledKey, a_entry.enabled } };
		for (const auto& [key, value] : a_entry.values)
			settings::WriteValue(table, key, value);
		return table;
	}

	std::optional<Overrides::Entry> Overrides::Parse(Layer a_layer, std::string_view a_key, const toml::table& a_entry, std::string& a_error) const
	{
		Entry result{ .enabled = a_entry[kEnabledKey].value_or(false) };
		for (const auto& [key, node] : a_entry) {
			if (key.str() == kEnabledKey)
				continue;
			const auto& variables = GetVariables(a_layer);
			const auto variable = std::ranges::find(variables, key.str(), &FieldView::key);
			if (variable == variables.end() ||
				(a_layer == Layer::kLocation && !PeriodOf(a_key).empty() && !CanBlend(variable->defaultValue))) {
				a_error = std::string(key.str()) + ": not a setting this can override";
				return std::nullopt;
			}
			auto value = variable->read(node);
			if (!value) {
				a_error = value.error();
				return std::nullopt;
			}
			result.values.emplace(variable->key, std::move(*value));
		}
		return result;
	}

	const Overrides::Entry* Overrides::LayerEntries::At(std::string_view a_key) const
	{
		if (const auto own = entries.find(a_key); own != entries.end())
			return &own->second;
		const auto preset = base.find(a_key);
		return preset != base.end() ? &preset->second : nullptr;
	}

	void Overrides::Configure(const toml::table& a_feature, std::vector<std::string>& a_warnings, const toml::table& a_base)
	{
		const std::scoped_lock lock(_mutex);
		const auto read = [&](const toml::table& a_source, auto LayerEntries::* a_target) {
			for (auto& layer : _layers)
				(layer.*a_target).clear();
			for (const auto section : kSections) {
				const auto* table = a_source[section].as_table();
				if (!table)
					continue;
				for (const auto& [name, node] : *table) {
					const auto layer = LayerOf(section, name.str());
					auto& entries = _layers[static_cast<std::size_t>(layer)].*a_target;
					const auto key = NormalizeKey(layer, name.str());
					std::string error = "expected a unique '0xLocalFormID~Plugin.ext' and a table";
					const auto* values = node.as_table();
					auto entry = !key.empty() && values && !entries.contains(key) ? Parse(layer, key, *values, error) : std::nullopt;
					if (entry)
						entries.emplace(key, std::move(*entry));
					else
						a_warnings.push_back("features." + _feature + "." + std::string(section) + "." + std::string(name.str()) + ": " + error + "; ignoring");
				}
			}
		};
		read(a_base, &LayerEntries::base);
		read(a_feature, &LayerEntries::entries);
		OnEdited();
	}

	void Overrides::OnEdited()
	{
		_hasEnabled.store(std::ranges::any_of(_layers, [](const LayerEntries& a_layer) {
			const auto enabled = [](const auto& a_entry) { return a_entry.second.enabled; };
			return std::ranges::any_of(a_layer.entries, enabled) || std::ranges::any_of(a_layer.base, enabled);
		}),
			std::memory_order_release);
		_revision.fetch_add(1, std::memory_order_acq_rel);
	}

	std::vector<std::string> Overrides::Keys(Layer a_layer) const
	{
		const std::scoped_lock lock(_mutex);
		const auto& layer = _layers[static_cast<std::size_t>(a_layer)];
		std::set<std::string> keys;
		for (const auto* entries : { &layer.base, &layer.entries }) {
			for (const auto& [key, entry] : *entries)
				keys.insert(key);
		}
		return { keys.begin(), keys.end() };
	}

	std::optional<toml::table> Overrides::Get(Layer a_layer, std::string_view a_key) const
	{
		const std::scoped_lock lock(_mutex);
		const auto* entry = _layers[static_cast<std::size_t>(a_layer)].At(a_key);
		return entry ? std::optional{ Serialize(*entry) } : std::nullopt;
	}

	bool Overrides::IsOwn(Layer a_layer, std::string_view a_key) const
	{
		const std::scoped_lock lock(_mutex);
		return _layers[static_cast<std::size_t>(a_layer)].entries.contains(a_key);
	}

	toml::table Overrides::Snapshot() const
	{
		toml::table sections;
		for (std::size_t i = 0; i < _layers.size(); ++i) {
			const auto layer = static_cast<Layer>(i);
			for (const auto& key : Keys(layer)) {
				auto& section = *sections.emplace<toml::table>(SectionOf(layer)).first->second.as_table();
				section.insert(key, *Get(layer, key));
			}
		}
		return sections;
	}

	bool Overrides::IsEnabled(Layer a_layer, std::string_view a_target) const
	{
		const std::scoped_lock lock(_mutex);
		return Find(a_layer, a_target) || std::ranges::any_of(kPeriods, [&](std::string_view a_period) { return Find(a_layer, EntryKey(a_target, a_period)) != nullptr; });
	}

	bool Overrides::Set(Layer a_layer, std::string_view a_key, const toml::table* a_entry, std::string& a_error)
	{
		const auto key = NormalizeKey(a_layer, a_key);
		if (key.empty()) {
			a_error = std::string(a_key) + ": expected '0xLocalFormID~Plugin.ext'";
			return false;
		}
		const std::scoped_lock lock(_mutex);
		auto& entries = _layers[static_cast<std::size_t>(a_layer)].entries;
		if (a_entry) {
			auto entry = Parse(a_layer, key, *a_entry, a_error);
			if (!entry)
				return false;
			entries.insert_or_assign(key, std::move(*entry));
		} else {
			entries.erase(key);
		}
		OnEdited();
		return true;
	}

	feature_config::WriteResult Overrides::Save(Layer a_layer) const
	{
		toml::table section;
		{
			const std::scoped_lock lock(_mutex);
			for (std::size_t i = 0; i < _layers.size(); ++i) {
				if (SectionOf(static_cast<Layer>(i)) != SectionOf(a_layer))
					continue;
				for (const auto& [key, entry] : _layers[i].entries)
					section.insert(key, Serialize(entry));
			}
		}
		const std::array path{ std::string_view("features"), std::string_view(_feature), SectionOf(a_layer) };
		return feature_config::UpdateOwnedSettings(path, section);
	}

	const Values* Overrides::Find(Layer a_layer, std::string_view a_key) const
	{
		const auto* entry = _layers[static_cast<std::size_t>(a_layer)].At(a_key);
		return entry && entry->enabled ? &entry->values : nullptr;
	}

	Overrides::Source Overrides::FindSource(Layer a_layer, std::string_view a_target, const State& a_state) const
	{
		Source source;
		if (!a_target.empty())
			source.flat = Find(a_layer, a_target);
		std::array<std::size_t, 2> active{};
		std::size_t count = 0;
		for (std::size_t i = 0; i < kPeriods.size() && count < active.size(); ++i) {
			if (a_state.periods[i] > 0.0f)
				active[count++] = i;
		}
		for (std::size_t i = 0; i < count; ++i)
			source.periods[i] = Find(a_layer, EntryKey(a_target, kPeriods[active[i]]));
		if (count == 1)
			source.periods[1] = source.periods[0];
		else if (count == 2)
			source.second = a_state.periods[active[1]];
		return source;
	}

	std::optional<settings::Value> Overrides::Pick(const Source& a_source, std::string_view a_key, const settings::Value& a_lower)
	{
		const auto pick = [&](const Values* a_entry) -> const settings::Value* {
			if (!a_entry)
				return nullptr;
			const auto found = a_entry->find(a_key);
			return found != a_entry->end() ? &found->second : nullptr;
		};
		const auto* flat = pick(a_source.flat);
		const auto* first = pick(a_source.periods[0]);
		const auto* second = pick(a_source.periods[1]);
		if (!first && !second)
			return flat ? std::optional{ *flat } : std::nullopt;
		const auto& lower = flat ? *flat : a_lower;
		return Blend(first ? *first : lower, second ? *second : lower, a_source.second);
	}

	Resolved Overrides::Resolve(const State& a_state, const Values& a_base) const
	{
		Resolved result;
		if (!a_state.active)
			return result;
		const std::scoped_lock lock(_mutex);
		Source interior, timeOfDay, from, to;
		if (a_state.interior) {
			interior.flat = Find(Layer::kInterior, kInteriorKey);
		} else {
			timeOfDay = FindSource(Layer::kTimeOfDay, {}, a_state);
			to = FindSource(Layer::kWeather, a_state.weather, a_state);
			if (a_state.weatherPct < 1.0f)
				from = FindSource(Layer::kWeather, a_state.previousWeather, a_state);
		}
		std::vector<Source> locations;
		for (const auto& target : a_state.locations)
			locations.push_back(FindSource(Layer::kLocation, target, a_state));

		for (const auto& [key, base] : a_base) {
			std::optional<settings::Value> value;
			const auto lower = [&]() -> const settings::Value& { return value ? *value : base; };
			const auto apply = [&](std::optional<settings::Value> a_value) {
				if (a_value)
					value = std::move(a_value);
				return a_value.has_value();
			};
			apply(Pick(interior, key, base));
			apply(Pick(timeOfDay, key, base));
			const auto previous = Pick(from, key, lower());
			const auto current = Pick(to, key, lower());
			if (previous || current)
				value = Blend(previous ? *previous : lower(), current ? *current : lower(), a_state.weatherPct);
			if (a_state.interior || !IsInteriorOnly(_feature, key)) {
				for (const auto& location : locations) {
					if (apply(Pick(location, key, lower())))
						result.located.insert(key);
				}
			}
			if (value)
				result.values.emplace(key, std::move(*value));
		}
		return result;
	}
}
