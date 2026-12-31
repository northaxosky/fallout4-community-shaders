#pragma once

#include "Settings/KeyedSection.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

namespace cs::scene
{
	using settings::kEnabledKey;
	using settings::Values;

	// The parts of a scene that can hold their own setting values.
	enum class Layer : std::uint8_t
	{
		kTimeOfDay,
		kWeather,
		kInterior,
		kLocation,
		kCount
	};

	// The TOML sections under `[features.X]` that hold the layers.
	inline constexpr std::array<std::string_view, 2> kSections{ "weather", "scene" };

	inline constexpr std::string_view kInteriorKey = "interior";
	inline constexpr std::array<std::string_view, 6> kPeriods{ "dawn", "sunrise", "day", "sunset", "dusk", "night" };
	inline constexpr std::array<const char*, kPeriods.size()> kPeriodNames{ "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night" };

	// A place's own transition length in seconds, kept in its entries.
	inline constexpr std::string_view kTransitionKey = "__transition";
	const settings::FieldView& TransitionField();

	// "<target>@<period>", or the one that is not empty.
	std::string EntryKey(std::string_view a_target, std::string_view a_period);
	struct KeyParts
	{
		std::string_view target;
		std::string_view period;
	};
	// Undoes EntryKey; either part can be empty.
	KeyParts SplitKey(std::string_view a_key);

	// Floats and vectors of them; anything else switches.
	bool CanBlend(const settings::Value& a_value);

	// Values that cannot blend switch halfway.
	settings::Value Blend(const settings::Value& a_from, const settings::Value& a_to, float a_factor);

	// What the player is in now, as the entry keys that name it.
	struct State
	{
		// False in the main menu, while loading and without a player cell.
		bool active = false;
		bool interior = false;
		std::string weather, previousWeather;
		float weatherPct = 1.0f;
		// Shares of kPeriods; one or two neighbors, summing to 1.
		std::array<float, kPeriods.size()> periods{};
		// Worldspace, location types, region, locations, cell.
		std::vector<std::string> locations;

		bool operator==(const State&) const = default;
	};

	// An entry that decides a setting, ignoring the periods of a target.
	struct Decider
	{
		Layer layer;
		std::string entry;

		auto operator<=>(const Decider&) const = default;
	};

	struct Resolved
	{
		Values values;
		std::map<std::string, Decider, std::less<>> deciders;
		// Settings a location decides, with its transition length if any.
		std::map<std::string, std::optional<float>, std::less<>> located;
	};

	// One feature's scene overrides: entry key to values, per layer.
	class Overrides
	{
	public:
		void Bind(std::string_view a_feature, const settings::SchemaView& a_schema);
		// The sections that hold a setting of this feature; empty before Bind.
		std::span<settings::KeyedSection* const> Sections() const noexcept { return _bound; }

		// The settings a layer may change, by upstream's SceneSettingsPolicy.
		const settings::SchemaView& GetVariables(Layer a_layer) const { return _variables[static_cast<std::size_t>(a_layer)]; }
		// Every key that holds an entry.
		std::vector<std::string> Keys(Layer a_layer) const;
		// An entry as written to the TOML, with its `__enabled` flag.
		std::optional<toml::table> Get(Layer a_layer, std::string_view a_key) const;
		// All day or in any period.
		bool IsEnabled(Layer a_layer, std::string_view a_target) const;
		// False for a preset's entry.
		bool IsOwn(Layer a_layer, std::string_view a_key) const;
		// Applies live; a null entry removes the player's.
		bool Set(Layer a_layer, std::string_view a_key, const toml::table* a_entry, std::string& a_error);
		// The target's entry plus the source values it can take; null for none.
		std::optional<toml::table> Merge(Layer a_from, std::string_view a_source, Layer a_to, std::string_view a_target) const;
		// Writes the section that holds the layer.
		feature_config::WriteResult Save(Layer a_layer) const;

		// Changes with every edit.
		std::uint32_t Revision() const noexcept { return _sections[0].Revision() + _sections[1].Revision(); }
		bool HasEnabled() const noexcept { return _sections[0].HasEnabled() || _sections[1].HasEnabled(); }
		// The values the scene lays over a_base; empty without an override.
		Resolved Resolve(const State& a_state, const Values& a_base) const;

	private:
		using Entries = settings::KeyedSection::Entries;

		settings::KeyedSection& SectionOf(Layer a_layer) { return _sections[a_layer == Layer::kWeather ? 0 : 1]; }
		const settings::KeyedSection& SectionOf(Layer a_layer) const { return const_cast<Overrides*>(this)->SectionOf(a_layer); }

		// One target's enabled entries for the current period or two.
		struct Source
		{
			const Values* flat = nullptr;
			std::array<const Values*, 2> periods{};
			float second = 0.0f;
			std::optional<float> transition;
		};
		static Source FindSource(const Entries& a_entries, std::string_view a_target, const State& a_state);
		// The target's value, unset periods taking a_lower; null without one.
		static std::optional<settings::Value> Pick(const Source& a_source, std::string_view a_key, const settings::Value& a_lower);

		std::string _feature;
		std::array<settings::SchemaView, static_cast<std::size_t>(Layer::kCount)> _variables;
		// The order of kSections.
		std::array<settings::KeyedSection, kSections.size()> _sections;
		std::vector<settings::KeyedSection*> _bound;
	};
}
