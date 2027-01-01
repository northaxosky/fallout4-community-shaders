#include "Settings/SceneOverrides.h"

#include "Settings/RowFields.h"
#include "World/FormKey.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <utility>

namespace cs::scene
{
	namespace
	{
		using settings::FieldView;
		using settings::SchemaView;

		constexpr std::array<std::string_view, 8> kSkyFeatures{
			"CloudShadows", "ImageBasedLighting", "RealRain", "ScreenSpaceGI", "ScreenSpaceShadows",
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

		// The layer of an entry in the scene section.
		Layer SceneLayer(std::string_view a_key)
		{
			return a_key == kInteriorKey                  ? Layer::kInterior :
			       std::ranges::contains(kPeriods, a_key) ? Layer::kTimeOfDay :
			                                                Layer::kLocation;
		}

		Layer LayerOf(std::string_view a_section, std::string_view a_name)
		{
			return a_section == kSections[0] ? Layer::kWeather : SceneLayer(a_name);
		}

		// The canonical spelling; empty when the layer has no such entry.
		std::string NormalizeKey(Layer a_layer, std::string_view a_key)
		{
			if (a_layer == Layer::kInterior || a_layer == Layer::kTimeOfDay)
				return SceneLayer(a_key) == a_layer ? std::string(a_key) : std::string{};
			const auto parts = SplitKey(a_key);
			const auto target = engine::NormalizeFormKey(parts.target);
			return target.empty() ? target : EntryKey(target, parts.period);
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
			// The grade has its own time and location layers. The scene editor supplies weather values.
			if (a_feature == "PostProcessing")
				return a_layer == Layer::kWeather && (std::holds_alternative<float>(a_field.defaultValue) ||
														 std::holds_alternative<settings::Float3>(a_field.defaultValue) ||
														 std::holds_alternative<settings::Color4>(a_field.defaultValue));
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

		SchemaView Variables(Layer a_layer, std::string_view a_feature, const SchemaView& a_schema)
		{
			SchemaView result;
			std::ranges::copy_if(a_schema, std::back_inserter(result),
				[&](const FieldView& a_field) { return Allows(a_layer, a_feature, a_field); });
			return result;
		}

		// The enabled entry's values, or null.
		const Values* Find(const settings::KeyedSection::Entries& a_entries, std::string_view a_key)
		{
			const auto entry = a_entries.find(a_key);
			return entry != a_entries.end() && settings::KeyedSection::IsEnabled(*entry->second) ? entry->second.get() : nullptr;
		}
	}

	const settings::FieldView& TransitionField()
	{
		constexpr settings::Range<float> range{ 0.0f, 300.0f };
		static const auto field = settings::NumberRow({ std::string(kTransitionKey), "Transition Length", "Seconds to blend in this place outdoors." }, range, range);
		return field;
	}

	std::string EntryKey(std::string_view a_target, std::string_view a_period)
	{
		std::string key(a_target);
		if (!key.empty() && !a_period.empty())
			key += '@';
		return key.append(a_period);
	}

	KeyParts SplitKey(std::string_view a_key)
	{
		const auto separator = a_key.rfind('@');
		const bool whole = separator == std::string_view::npos;
		const auto period = whole ? a_key : a_key.substr(separator + 1);
		if (!std::ranges::contains(kPeriods, period))
			return { a_key, {} };
		return { whole ? std::string_view{} : a_key.substr(0, separator), period };
	}

	bool CanBlend(const settings::Value& a_value)
	{
		return std::visit([](const auto& a_held) {
			using T = std::remove_cvref_t<decltype(a_held)>;
			return std::floating_point<T> || settings::FloatArray<T>;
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
			} else if constexpr (settings::FloatArray<T>) {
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

	void Overrides::Bind(std::string_view a_feature, const SchemaView& a_schema)
	{
		_feature = a_feature;
		for (std::size_t i = 0; i < _variables.size(); ++i)
			_variables[i] = Variables(static_cast<Layer>(i), a_feature, a_schema);
		_bound.clear();
		for (std::size_t i = 0; i < kSections.size(); ++i) {
			const auto section = kSections[i];
			// Location takes every field that the scene section's other layers do.
			auto entry = GetVariables(section == kSections[0] ? Layer::kWeather : Layer::kLocation);
			if (entry.empty())
				continue;
			if (section != kSections[0])
				entry.push_back(TransitionField());
			_sections[i].Bind(
				{ .path = { "features", _feature, std::string(section) }, .entry = std::move(entry), .entryName = [section](std::string_view a_name) { return NormalizeKey(LayerOf(section, a_name), a_name); } },
				[section, feature = _feature](std::string_view a_key, const FieldView& a_field) {
					const auto layer = LayerOf(section, a_key);
					if (a_field.key == kTransitionKey)
						return layer == Layer::kLocation;
					return Allows(layer, feature, a_field) &&
				           (layer != Layer::kLocation || SplitKey(a_key).period.empty() || CanBlend(a_field.defaultValue));
				});
			_bound.push_back(&_sections[i]);
		}
	}

	std::vector<std::string> Overrides::Keys(Layer a_layer) const
	{
		auto keys = SectionOf(a_layer).Keys();
		if (a_layer != Layer::kWeather)
			std::erase_if(keys, [&](std::string_view a_key) { return SceneLayer(a_key) != a_layer; });
		return keys;
	}

	std::optional<toml::table> Overrides::Get(Layer a_layer, std::string_view a_key) const
	{
		return SectionOf(a_layer).Get(a_key);
	}

	bool Overrides::IsOwn(Layer a_layer, std::string_view a_key) const
	{
		return SectionOf(a_layer).IsOwn(a_key);
	}

	bool Overrides::IsEnabled(Layer a_layer, std::string_view a_target) const
	{
		const auto entries = SectionOf(a_layer).Read();
		return Find(*entries, a_target) || std::ranges::any_of(kPeriods, [&](std::string_view a_period) { return Find(*entries, EntryKey(a_target, a_period)) != nullptr; });
	}

	bool Overrides::Set(Layer a_layer, std::string_view a_key, const toml::table* a_entry, std::string& a_error)
	{
		return SectionOf(a_layer).Set(a_key, a_entry, a_error);
	}

	std::optional<toml::table> Overrides::Merge(Layer a_from, std::string_view a_source, Layer a_to, std::string_view a_target) const
	{
		const auto source = Get(a_from, a_source);
		if (!source)
			return std::nullopt;
		auto fields = GetVariables(a_to);
		if (!SplitKey(a_target).period.empty())
			std::erase_if(fields, [](const FieldView& a_field) { return !CanBlend(a_field.defaultValue); });
		if (a_to == Layer::kLocation)
			fields.push_back(TransitionField());
		// A new entry is on or off like the source.
		auto merged = Get(a_to, a_target).value_or(toml::table{ { kEnabledKey, (*source)[kEnabledKey].value_or(true) } });
		bool taken = false;
		for (const auto& field : fields) {
			if (const auto* value = source->get(field.key)) {
				merged.insert_or_assign(field.key, *value);
				taken = true;
			}
		}
		return taken ? std::optional{ std::move(merged) } : std::nullopt;
	}

	feature_config::WriteResult Overrides::Save(Layer a_layer) const
	{
		return SectionOf(a_layer).Save();
	}

	Overrides::Source Overrides::FindSource(const Entries& a_entries, std::string_view a_target, const State& a_state)
	{
		Source source;
		if (!a_target.empty())
			source.flat = Find(a_entries, a_target);
		std::array<std::size_t, 2> active{};
		std::size_t count = 0;
		for (std::size_t i = 0; i < kPeriods.size() && count < active.size(); ++i) {
			if (a_state.periods[i] > 0.0f)
				active[count++] = i;
		}
		for (std::size_t i = 0; i < count; ++i)
			source.periods[i] = Find(a_entries, EntryKey(a_target, kPeriods[active[i]]));
		if (count == 1)
			source.periods[1] = source.periods[0];
		else if (count == 2)
			source.second = a_state.periods[active[1]];
		// The current period's length wins over the all-day one.
		for (const auto* entry : { source.flat, source.periods[1], source.periods[0] }) {
			if (!entry)
				continue;
			if (const auto seconds = entry->find(kTransitionKey); seconds != entry->end())
				source.transition = std::get<float>(seconds->second);
		}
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
		const auto weather = _sections[0].Read(), scene = _sections[1].Read();
		Source interior, timeOfDay, from, to;
		if (a_state.interior) {
			interior.flat = Find(*scene, kInteriorKey);
		} else {
			timeOfDay = FindSource(*scene, {}, a_state);
			to = FindSource(*weather, a_state.weather, a_state);
			if (a_state.weatherPct < 1.0f)
				from = FindSource(*weather, a_state.previousWeather, a_state);
		}
		std::vector<Source> locations;
		for (const auto& target : a_state.locations)
			locations.push_back(FindSource(*scene, target, a_state));

		const auto period = kPeriods[static_cast<std::size_t>(std::ranges::max_element(a_state.periods) - a_state.periods.begin())];
		for (const auto& [key, base] : a_base) {
			std::optional<settings::Value> value;
			const auto lower = [&]() -> const settings::Value& { return value ? *value : base; };
			const auto apply = [&](std::optional<settings::Value> a_value, Layer a_layer, std::string_view a_entry) {
				if (!a_value)
					return false;
				value = std::move(a_value);
				result.deciders.insert_or_assign(key, Decider{ a_layer, std::string(a_entry) });
				return true;
			};
			apply(Pick(interior, key, base), Layer::kInterior, kInteriorKey);
			apply(Pick(timeOfDay, key, base), Layer::kTimeOfDay, period);
			const auto previous = Pick(from, key, lower());
			const auto current = Pick(to, key, lower());
			if (previous || current)
				apply(Blend(previous ? *previous : lower(), current ? *current : lower(), a_state.weatherPct), Layer::kWeather, current ? a_state.weather : a_state.previousWeather);
			if (a_state.interior || !IsInteriorOnly(_feature, key)) {
				for (const auto& [target, location] : std::views::zip(a_state.locations, locations)) {
					if (apply(Pick(location, key, lower()), Layer::kLocation, target))
						result.located.insert_or_assign(key, location.transition);
				}
			}
			if (value)
				result.values.emplace(key, std::move(*value));
		}
		return result;
	}
}
