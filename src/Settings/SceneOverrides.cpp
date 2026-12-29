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

		constexpr std::array<std::string_view, static_cast<std::size_t>(Layer::kCount)> kSections{ "weather" };

		constexpr std::array<std::string_view, 7> kSkyFeatures{
			"CloudShadows", "ImageBasedLighting", "ScreenSpaceGI", "ScreenSpaceShadows",
			"Skylighting", "SubsurfaceScattering", "WetnessEffects"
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

		bool CanBlend(const FieldView& a_field)
		{
			return std::visit([](const auto& a_value) {
				using T = std::remove_cvref_t<decltype(a_value)>;
				return std::floating_point<T> || kIsFloatArray<T>;
			},
				a_field.defaultValue);
		}

		bool Allows(Layer, std::string_view a_feature, const FieldView& a_field)
		{
			if (a_field.timing != settings::ApplyTiming::kImmediate ||
				std::ranges::contains(kExcluded, std::pair{ a_feature, std::string_view(a_field.key) }))
				return false;
			// FO4: IBL's weather switches predate the blend rule; files hold them.
			return std::ranges::contains(kSkyFeatures, a_feature) &&
			       (CanBlend(a_field) || a_feature == "ImageBasedLighting");
		}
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

	SchemaView EntryFields(Layer a_layer, std::string_view a_feature, const SchemaView& a_schema)
	{
		auto fields = Variables(a_layer, a_feature, a_schema);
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

	std::optional<Overrides::Entry> Overrides::Parse(Layer a_layer, const toml::table& a_entry, std::string& a_error) const
	{
		Entry result{ .enabled = a_entry[kEnabledKey].value_or(false) };
		for (const auto& [key, node] : a_entry) {
			if (key.str() == kEnabledKey)
				continue;
			const auto& variables = GetVariables(a_layer);
			const auto variable = std::ranges::find(variables, key.str(), &FieldView::key);
			if (variable == variables.end()) {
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

	void Overrides::Configure(const toml::table& a_feature, std::vector<std::string>& a_warnings)
	{
		const std::scoped_lock lock(_mutex);
		for (std::size_t i = 0; i < _layers.size(); ++i) {
			auto& entries = _layers[i].entries;
			entries.clear();
			const auto* section = a_feature[kSections[i]].as_table();
			if (!section)
				continue;
			for (const auto& [name, node] : *section) {
				const auto key = engine::NormalizeFormKey(name.str());
				std::string error = "expected a unique '0xLocalFormID~Plugin.ext' and a table";
				const auto* values = node.as_table();
				auto entry = !key.empty() && values && !entries.contains(key) ? Parse(static_cast<Layer>(i), *values, error) : std::nullopt;
				if (entry)
					entries.emplace(key, std::move(*entry));
				else
					a_warnings.push_back("features." + _feature + "." + std::string(kSections[i]) + "." + std::string(name.str()) + ": " + error + "; ignoring");
			}
		}
		OnEdited();
	}

	void Overrides::OnEdited()
	{
		_hasEnabled.store(std::ranges::any_of(_layers, [](const LayerEntries& a_layer) {
			return std::ranges::any_of(a_layer.entries, [](const auto& a_entry) { return a_entry.second.enabled; });
		}),
			std::memory_order_release);
		_revision.fetch_add(1, std::memory_order_acq_rel);
	}

	std::optional<toml::table> Overrides::Get(Layer a_layer, std::string_view a_key) const
	{
		const std::scoped_lock lock(_mutex);
		const auto& entries = _layers[static_cast<std::size_t>(a_layer)].entries;
		const auto found = entries.find(a_key);
		if (found == entries.end())
			return std::nullopt;
		return Serialize(found->second);
	}

	bool Overrides::IsEnabled(Layer a_layer, std::string_view a_key) const
	{
		const std::scoped_lock lock(_mutex);
		return Find(a_layer, a_key) != nullptr;
	}

	bool Overrides::Set(Layer a_layer, std::string_view a_key, const toml::table* a_entry, std::string& a_error)
	{
		const auto key = engine::NormalizeFormKey(a_key);
		if (key.empty()) {
			a_error = std::string(a_key) + ": expected '0xLocalFormID~Plugin.ext'";
			return false;
		}
		const std::scoped_lock lock(_mutex);
		auto& entries = _layers[static_cast<std::size_t>(a_layer)].entries;
		if (a_entry) {
			auto entry = Parse(a_layer, *a_entry, a_error);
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
			for (const auto& [key, entry] : _layers[static_cast<std::size_t>(a_layer)].entries)
				section.insert(key, Serialize(entry));
		}
		const std::array path{ std::string_view("features"), std::string_view(_feature), kSections[static_cast<std::size_t>(a_layer)] };
		return feature_config::UpdateOwnedSettings(path, section);
	}

	const Values* Overrides::Find(Layer a_layer, std::string_view a_key) const
	{
		const auto& entries = _layers[static_cast<std::size_t>(a_layer)].entries;
		const auto found = entries.find(a_key);
		return found != entries.end() && found->second.enabled ? &found->second.values : nullptr;
	}

	Values Overrides::Resolve(const State& a_state, const Values& a_base) const
	{
		Values result;
		if (!a_state.active || a_state.interior)
			return result;
		const std::scoped_lock lock(_mutex);
		const auto* from = a_state.weatherPct < 1.0f ? Find(Layer::kWeather, a_state.previousWeather) : nullptr;
		const auto* to = Find(Layer::kWeather, a_state.weather);
		for (const auto& [key, lower] : a_base) {
			const auto pick = [&](const Values* a_entry) -> const settings::Value* {
				const auto found = a_entry ? a_entry->find(key) : Values::const_iterator{};
				return a_entry && found != a_entry->end() ? &found->second : nullptr;
			};
			const auto* previous = pick(from);
			const auto* current = pick(to);
			if (previous || current)
				result.emplace(key, Blend(previous ? *previous : lower, current ? *current : lower, a_state.weatherPct));
		}
		return result;
	}
}
