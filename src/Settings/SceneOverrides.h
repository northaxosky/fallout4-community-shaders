#pragma once

#include "Settings/FeatureConfig.h"
#include "Settings/SettingsMetadata.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

namespace cs::scene
{
	inline constexpr std::string_view kEnabledKey = "__enabled";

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

	// "<target>@<period>", or the one that is not empty.
	std::string EntryKey(std::string_view a_target, std::string_view a_period);

	// Floats and vectors of them; anything else switches.
	bool CanBlend(const settings::Value& a_value);

	using Values = std::map<std::string, settings::Value, std::less<>>;

	// Values that cannot blend switch halfway.
	settings::Value Blend(const settings::Value& a_from, const settings::Value& a_to, float a_factor);

	// The settings a layer may change, by upstream's SceneSettingsPolicy.
	settings::SchemaView Variables(Layer a_layer, std::string_view a_feature, const settings::SchemaView& a_schema);
	// The fields one entry of a TOML section may hold; empty for none.
	settings::SchemaView EntryFields(std::string_view a_section, std::string_view a_feature, const settings::SchemaView& a_schema);

	// The canonical spelling of an entry's name; empty when it names nothing.
	std::string CanonicalEntry(std::string_view a_section, std::string_view a_name);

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

	struct Resolved
	{
		Values values;
		// The settings whose value a location decides.
		std::set<std::string, std::less<>> located;
	};

	// One feature's scene overrides: entry key to values, per layer.
	class Overrides
	{
	public:
		void Bind(std::string_view a_feature, const settings::SchemaView& a_schema);
		// Drops malformed entries; the player's replace those of a_base.
		void Configure(const toml::table& a_feature, std::vector<std::string>& a_warnings, const toml::table& a_base = {});

		const settings::SchemaView& GetVariables(Layer a_layer) const { return _layers[static_cast<std::size_t>(a_layer)].variables; }
		// Every key that holds an entry.
		std::vector<std::string> Keys(Layer a_layer) const;
		// An entry as written to the TOML, with its `__enabled` flag.
		std::optional<toml::table> Get(Layer a_layer, std::string_view a_key) const;
		// All day or in any period.
		bool IsEnabled(Layer a_layer, std::string_view a_target) const;
		// False for a preset's entry.
		bool IsOwn(Layer a_layer, std::string_view a_key) const;
		// Every entry, as the sections of `[features.X]`.
		toml::table Snapshot() const;
		// Applies live; a null entry removes the player's.
		bool Set(Layer a_layer, std::string_view a_key, const toml::table* a_entry, std::string& a_error);
		// Writes the section that holds the layer.
		feature_config::WriteResult Save(Layer a_layer) const;

		// Changes with every edit.
		std::uint32_t Revision() const noexcept { return _revision.load(std::memory_order_acquire); }
		bool HasEnabled() const noexcept { return _hasEnabled.load(std::memory_order_acquire); }
		// The values the scene lays over a_base; empty without an override.
		Resolved Resolve(const State& a_state, const Values& a_base) const;

	private:
		struct Entry
		{
			bool enabled = false;
			Values values;
		};
		struct LayerEntries
		{
			settings::SchemaView variables;
			std::map<std::string, Entry, std::less<>> entries;
			std::map<std::string, Entry, std::less<>> base;

			// The player's entry, else the presets'.
			const Entry* At(std::string_view a_key) const;
		};

		static toml::table Serialize(const Entry& a_entry);
		std::optional<Entry> Parse(Layer a_layer, std::string_view a_key, const toml::table& a_entry, std::string& a_error) const;
		void OnEdited();
		// The enabled entry's values, or null.
		const Values* Find(Layer a_layer, std::string_view a_key) const;

		// One target's enabled entries for the current period or two.
		struct Source
		{
			const Values* flat = nullptr;
			std::array<const Values*, 2> periods{};
			float second = 0.0f;
		};
		Source FindSource(Layer a_layer, std::string_view a_target, const State& a_state) const;
		// The target's value, unset periods taking a_lower; null without one.
		static std::optional<settings::Value> Pick(const Source& a_source, std::string_view a_key, const settings::Value& a_lower);

		std::string _feature;
		mutable std::mutex _mutex;
		std::array<LayerEntries, static_cast<std::size_t>(Layer::kCount)> _layers;
		std::atomic<std::uint32_t> _revision{ 0 };
		std::atomic_bool _hasEnabled{ false };
	};
}
