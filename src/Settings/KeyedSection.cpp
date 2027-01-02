#include "Settings/KeyedSection.h"

#include <algorithm>
#include <ranges>
#include <utility>

namespace cs::settings
{
	void KeyedSection::Bind(Section a_section, Accepts a_accepts)
	{
		const std::scoped_lock lock(_mutex);
		_section = std::move(a_section);
		_section.openMap = true;
		_section.entry.insert(_section.entry.begin(), {
														  .key = std::string(kEnabledKey),
														  .description = "Apply this entry.",
														  .defaultValue = _section.mergeRows,
														  .read = [](const toml::node& a_node) -> std::expected<Value, std::string> {
															  if (const auto* value = a_node.as_boolean())
																  return value->get();
															  return std::unexpected(std::string(kEnabledKey) + ": expected boolean");
														  },
													  });
		_accepts = std::move(a_accepts);
	}

	bool KeyedSection::IsEnabled(const Values& a_entry)
	{
		const auto found = a_entry.find(kEnabledKey);
		return found == a_entry.end() || std::get<bool>(found->second);
	}

	toml::table KeyedSection::Serialize(const Values& a_entry)
	{
		toml::table table;
		for (const auto& [key, value] : a_entry)
			WriteValue(table, key, value);
		return table;
	}

	std::optional<Values> KeyedSection::Parse(std::string_view a_key, const toml::table& a_entry, std::string& a_error) const
	{
		Values result;
		// A merged entry without a switch follows the layer below.
		if (!_section.mergeRows)
			result.emplace(kEnabledKey, false);
		for (const auto& [key, node] : a_entry) {
			const auto field = std::ranges::find(_section.entry, key.str(), &FieldView::key);
			if (field == _section.entry.end() || (_accepts && field->key != kEnabledKey && !_accepts(a_key, *field))) {
				a_error = std::string(key.str()) + ": not a setting this can override";
				return std::nullopt;
			}
			auto value = field->read(node);
			if (!value) {
				a_error = value.error();
				return std::nullopt;
			}
			result.insert_or_assign(field->key, std::move(*value));
		}
		return result;
	}

	void KeyedSection::KeepOwn(std::string_view a_key, Values& a_entry) const
	{
		if (!_section.mergeRows)
			return;
		const auto base = _base.find(a_key);
		std::erase_if(a_entry, [&](const auto& a_field) {
			const auto& [key, value] = a_field;
			if (base != _base.end()) {
				if (const auto below = base->second.find(key); below != base->second.end())
					return below->second == value;
			}
			return key == kEnabledKey && std::get<bool>(value);
		});
	}

	std::shared_ptr<const Values> KeyedSection::Combine(std::string_view a_key) const
	{
		const auto own = _own.find(a_key);
		const auto base = _base.find(a_key);
		if (own == _own.end())
			return base == _base.end() ? nullptr : std::make_shared<const Values>(base->second);
		auto values = own->second;
		if (_section.mergeRows && base != _base.end())
			values.insert(base->second.begin(), base->second.end());
		return std::make_shared<const Values>(std::move(values));
	}

	void KeyedSection::Configure(const toml::table& a_feature, std::vector<std::string>& a_warnings, const toml::table& a_base)
	{
		const std::scoped_lock lock(_mutex);
		const auto read = [&](const toml::table& a_source, Layer& a_target) {
			a_target.clear();
			const auto* table = a_source[Name()].as_table();
			if (!table)
				return;
			for (const auto& [name, node] : *table) {
				const auto key = _section.entryName(name.str());
				std::string error = "expected a unique '0xLocalFormID~Plugin.ext' and a table";
				const auto* values = node.as_table();
				auto entry = !key.empty() && values && !a_target.contains(key) ? Parse(key, *values, error) : std::nullopt;
				if (entry)
					a_target.emplace(key, std::move(*entry));
				else
					a_warnings.push_back("features." + _section.path[1] + "." + std::string(Name()) + "." + std::string(name.str()) + ": " + error + "; ignoring");
			}
		};
		read(a_base, _base);
		read(a_feature, _own);
		for (auto& [key, entry] : _own)
			KeepOwn(key, entry);
		if (_section.mergeRows)
			std::erase_if(_own, [](const auto& a_entry) { return a_entry.second.empty(); });

		Entries entries;
		for (const auto* layer : { &_base, &_own }) {
			for (const auto& key : *layer | std::views::keys)
				entries.insert_or_assign(key, Combine(key));
		}
		Publish(std::move(entries));
	}

	void KeyedSection::Publish(Entries a_entries)
	{
		_hasEnabled.store(std::ranges::any_of(a_entries, [](const auto& a_entry) { return IsEnabled(*a_entry.second); }), std::memory_order_release);
		_entries = std::make_shared<const Entries>(std::move(a_entries));
		_revision.fetch_add(1, std::memory_order_acq_rel);
	}

	std::shared_ptr<const KeyedSection::Entries> KeyedSection::Read() const
	{
		const std::scoped_lock lock(_mutex);
		return _entries;
	}

	std::vector<std::string> KeyedSection::Keys() const
	{
		return *Read() | std::views::keys | std::ranges::to<std::vector>();
	}

	std::optional<toml::table> KeyedSection::Get(std::string_view a_key) const
	{
		const auto entries = Read();
		const auto found = entries->find(a_key);
		if (found == entries->end())
			return std::nullopt;
		auto table = Serialize(*found->second);
		table.insert(kEnabledKey, IsEnabled(*found->second));
		return table;
	}

	std::optional<Value> KeyedSection::BaseValue(std::string_view a_key, std::string_view a_field) const
	{
		const std::scoped_lock lock(_mutex);
		const auto entry = _base.find(a_key);
		if (entry == _base.end())
			return std::nullopt;
		const auto value = entry->second.find(a_field);
		return value != entry->second.end() ? std::optional{ value->second } : std::nullopt;
	}

	bool KeyedSection::IsOwn(std::string_view a_key, std::string_view a_field) const
	{
		const std::scoped_lock lock(_mutex);
		const auto entry = _own.find(a_key);
		return entry != _own.end() && (a_field.empty() || entry->second.contains(a_field));
	}

	toml::table KeyedSection::Snapshot() const
	{
		toml::table section;
		for (const auto& key : Keys()) {
			if (auto entry = Get(key))
				section.insert(key, std::move(*entry));
		}
		return section;
	}

	bool KeyedSection::Set(std::string_view a_key, const toml::table* a_entry, std::string& a_error)
	{
		const auto key = _section.entryName(a_key);
		if (key.empty()) {
			a_error = std::string(a_key) + ": expected '0xLocalFormID~Plugin.ext'";
			return false;
		}
		const std::scoped_lock lock(_mutex);
		auto own = a_entry ? Parse(key, *a_entry, a_error) : Values{};
		if (!own)
			return false;
		KeepOwn(key, *own);
		// An empty entry is no entry; an unmerged one always holds its switch.
		if (own->empty())
			_own.erase(key);
		else
			_own.insert_or_assign(key, std::move(*own));

		auto entries = *_entries;
		if (auto combined = Combine(key))
			entries.insert_or_assign(key, std::move(combined));
		else
			entries.erase(key);
		Publish(std::move(entries));
		return true;
	}

	feature_config::WriteResult KeyedSection::Save() const
	{
		toml::table section;
		{
			const std::scoped_lock lock(_mutex);
			for (const auto& [key, entry] : _own)
				section.insert(key, Serialize(entry));
		}
		const std::vector<std::string_view> path(_section.path.begin(), _section.path.end());
		return feature_config::UpdateOwnedSettings(path, section);
	}
}
