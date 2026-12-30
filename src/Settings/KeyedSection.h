#pragma once

#include "Settings/FeatureConfig.h"
#include "Settings/SettingsMetadata.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

namespace cs::settings
{
	inline constexpr std::string_view kEnabledKey = "__enabled";

	// A TOML section of entries by key: the player's over the enabled presets'.
	class KeyedSection
	{
	public:
		// Shared by readers; an edit replaces the map.
		using Entries = std::map<std::string, std::shared_ptr<const Values>, std::less<>>;
		using Accepts = std::function<bool(std::string_view a_key, const FieldView& a_field)>;

		// a_section names the path, the fields, the key check and the merge rule.
		// a_accepts narrows the fields by entry key; empty allows all.
		void Bind(Section a_section, Accepts a_accepts = {});
		const Section& Describe() const noexcept { return _section; }
		std::string_view Name() const noexcept { return _section.path.back(); }

		// Drops malformed entries. Both tables are a `[features.X]`.
		void Configure(const toml::table& a_feature, std::vector<std::string>& a_warnings, const toml::table& a_base = {});

		// What applies now, both layers combined.
		std::shared_ptr<const Entries> Read() const;
		// An entry without a switch is on.
		static bool IsEnabled(const Values& a_entry);
		bool HasEnabled() const noexcept { return _hasEnabled.load(std::memory_order_acquire); }
		// Every key that holds an entry.
		std::vector<std::string> Keys() const;
		// An entry as written to the TOML, with its `__enabled` flag.
		std::optional<toml::table> Get(std::string_view a_key) const;
		// The presets' value of one field.
		std::optional<Value> BaseValue(std::string_view a_key, std::string_view a_field) const;
		// False for a preset's entry or field.
		bool IsOwn(std::string_view a_key, std::string_view a_field = {}) const;
		// Every entry, as a preset holds the section.
		toml::table Snapshot() const;

		// Applies live; a null entry removes the player's.
		// With merged fields, one missing from a_entry returns to the presets.
		bool Set(std::string_view a_key, const toml::table* a_entry, std::string& a_error);
		feature_config::WriteResult Save() const;

		// Changes with every edit.
		std::uint32_t Revision() const noexcept { return _revision.load(std::memory_order_acquire); }

	private:
		using Layer = std::map<std::string, Values, std::less<>>;

		static toml::table Serialize(const Values& a_entry);
		std::optional<Values> Parse(std::string_view a_key, const toml::table& a_entry, std::string& a_error) const;
		// Drops the merged fields that the presets give anyway.
		void KeepOwn(std::string_view a_key, Values& a_entry) const;
		std::shared_ptr<const Values> Combine(std::string_view a_key) const;
		void Publish(Entries a_entries);

		Section _section;
		Accepts _accepts;
		mutable std::mutex _mutex;
		Layer _own, _base;
		std::shared_ptr<const Entries> _entries = std::make_shared<const Entries>();
		std::atomic<std::uint32_t> _revision{ 0 };
		std::atomic_bool _hasEnabled{ false };
	};
}
