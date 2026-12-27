#pragma once

#include "Settings/SettingsSchema.h"
#include "World/FormKey.h"
#include "World/FormProfiles.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <mutex>
#include <set>
#include <span>

namespace cs::profiles
{
	// Typed per-form overrides of a feature's settings, kept as one TOML table.
	template <class Schema>
	class Registry : public Profiles
	{
	public:
		using Settings = typename Schema::SettingsType;

		// a_shipped is TOML in the table's own format; user entries replace it.
		Registry(std::string_view a_table, const Schema& a_schema, std::span<const std::string_view> a_keys, std::string_view a_shipped = {}) :
			_table(a_table), _schema(a_schema), _keys(a_keys), _shippedText(a_shipped)
		{}

		std::string_view Table() const override { return _table; }

		bool Configure(const toml::node* a_node, std::string& a_error)
		{
			Overrides shipped, stored;
			const auto shippedTable = toml::parse(_shippedText);
			if (!ParseOverrides(shippedTable, shipped, a_error) || (a_node && !ParseOverrides(*a_node, stored, a_error)))
				return false;
			const std::scoped_lock lock(_mutex);
			_shipped = std::move(shipped);
			_overrides = std::move(stored);
			_overrides.insert(_shipped.begin(), _shipped.end());
			return true;
		}

		// a_base with the form's enabled overrides applied.
		Settings Overlay(const Settings& a_base, std::string_view a_form) const
		{
			const std::scoped_lock lock(_mutex);
			Settings result = a_base;
			if (const auto* entry = Find(a_form)) {
				std::apply([&](const auto&... fields) {
					((entry->keys.contains(fields.key) ? void(result.*fields.member = entry->values.*fields.member) : void()), ...);
				},
					_schema.fields);
			}
			return result;
		}

		settings::SchemaView Variables() const override
		{
			const auto all = settings::MakeSchemaView(_schema);
			settings::SchemaView result;
			for (const auto key : _keys) {
				if (const auto found = std::ranges::find(all, key, &settings::FieldView::key); found != all.end())
					result.push_back(*found);
			}
			return result;
		}

		bool IsActive(std::string_view a_form) const override
		{
			const std::scoped_lock lock(_mutex);
			return Find(a_form) != nullptr;
		}

		std::optional<toml::table> Get(std::string_view a_form) const override
		{
			const std::scoped_lock lock(_mutex);
			const auto found = _overrides.find(a_form);
			if (found == _overrides.end())
				return std::nullopt;
			return SerializeOverride(found->second);
		}

		bool Set(std::string_view a_form, const toml::table* a_profile, std::string& a_error) override
		{
			const auto identity = ParseIdentity(a_form);
			if (identity.empty()) {
				a_error = _table + "." + std::string(a_form) + ": expected '0xLocalFormID~Plugin.ext'";
				return false;
			}
			std::optional<Override> value;
			if (a_profile) {
				value.emplace();
				if (!ParseOverride(*a_profile, *value, a_error)) {
					a_error = _table + "." + identity + "." + a_error;
					return false;
				}
			}
			const std::scoped_lock lock(_mutex);
			if (value)
				_overrides.insert_or_assign(identity, std::move(*value));
			else if (const auto shipped = _shipped.find(identity); shipped != _shipped.end())
				_overrides.insert_or_assign(identity, shipped->second);
			else
				_overrides.erase(identity);
			return true;
		}

		toml::table Serialize() const override
		{
			const std::scoped_lock lock(_mutex);
			toml::table table;
			for (const auto& [identity, value] : _overrides) {
				auto entry = SerializeOverride(value);
				const auto shipped = _shipped.find(identity);
				if (shipped == _shipped.end() || SerializeOverride(shipped->second) != entry)
					table.insert(identity, std::move(entry));
			}
			return table;
		}

	protected:
		struct Override
		{
			bool enabled = false;
			Settings values;
			std::set<std::string, std::less<>> keys;
		};

		const Override* Find(std::string_view a_id) const
		{
			const auto found = _overrides.find(a_id);
			return found != _overrides.end() && found->second.enabled ? &found->second : nullptr;
		}

		const std::string _table;
		const Schema& _schema;
		mutable std::mutex _mutex;

	private:
		using Overrides = std::map<std::string, Override, std::less<>>;

		// Normalizes "0xID~Plugin.ext"; empty when malformed.
		static std::string ParseIdentity(std::string_view a_text)
		{
			std::uint32_t id = 0;
			const auto separator = a_text.find('~');
			const auto plugin = separator != std::string_view::npos ? a_text.substr(separator + 1) : std::string_view{};
			auto text = a_text.substr(0, separator);
			if (text.starts_with("0x") || text.starts_with("0X"))
				text.remove_prefix(2);
			const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
			if (ec != std::errc{} || end != text.data() + text.size() || id == 0 || id > 0xFFFFFF || plugin.empty())
				return {};
			return engine::FormatFormKey(id, plugin);
		}

		bool ParseOverrides(const toml::node& a_node, Overrides& a_overrides, std::string& a_error) const
		{
			const auto* table = a_node.as_table();
			if (!table) {
				a_error = _table + ": expected a table keyed by '0xLocalFormID~Plugin.ext'";
				return false;
			}
			for (const auto& [key, node] : *table) {
				const auto identity = ParseIdentity(key.str());
				const auto* values = node.as_table();
				if (identity.empty() || !values || a_overrides.contains(identity)) {
					a_error = _table + "." + std::string(key.str()) + ": expected a unique '0xLocalFormID~Plugin.ext' and settings table";
					return false;
				}
				Override value;
				if (!ParseOverride(*values, value, a_error)) {
					a_error = _table + "." + std::string(key.str()) + "." + a_error;
					return false;
				}
				a_overrides.emplace(identity, std::move(value));
			}
			return true;
		}

		bool ParseOverride(const toml::table& a_values, Override& a_value, std::string& a_error) const
		{
			EntryFlags flags;
			if (!settings::ParseTable(kEntryFlags, a_values, flags, a_error))
				return false;
			a_value.enabled = flags.enabled;
			auto settingsTable = a_values;
			settingsTable.erase(kEnabledKey);
			for (const auto& [name, entry] : settingsTable) {
				(void)entry;
				if (std::ranges::find(_keys, name.str()) == _keys.end()) {
					a_error = std::string(name.str()) + ": not a " + _table + " variable";
					return false;
				}
				a_value.keys.emplace(name.str());
			}
			return settings::ParseTable(_schema, settingsTable, a_value.values, a_error);
		}

		toml::table SerializeOverride(const Override& a_value) const
		{
			toml::table table;
			table.insert(kEnabledKey, a_value.enabled);
			std::apply([&](const auto&... fields) {
				const auto write = [&](const auto& field) {
					if (a_value.keys.contains(field.key))
						field.Write(table, a_value.values);
				};
				(write(fields), ...);
			},
				_schema.fields);
			return table;
		}

		std::span<const std::string_view> _keys;
		std::string_view _shippedText;
		Overrides _shipped, _overrides;
	};
}
