#include "World/Forms/FormEdits.h"

#include "Compat/Compat.h"
#include "Feature.h"
#include "Log.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameState.h"
#include "World/Sky.h"

#include "RE/P/PlayerCharacter.h"
#include "RE/T/TESLoadGameEvent.h"
#include "RE/T/TESObjectCELL.h"

#include <algorithm>
#include <numeric>
#include <ranges>
#include <utility>

namespace cs::forms
{
	namespace
	{
		auto* L = log::Get("cs.forms");

		class LoadGameSink final : public RE::BSTEventSink<RE::TESLoadGameEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESLoadGameEvent&, RE::BSTEventSource<RE::TESLoadGameEvent>*) override
			{
				FormEdits::Get().Reapply();
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		constexpr std::string_view kParentKey = "parent";
		constexpr std::string_view kInheritKey = "inherit";
		// Ends a loop that presets can build together.
		constexpr std::size_t kMaxParents = 8;

		const settings::Value* Find(const settings::Values& a_values, std::string_view a_key)
		{
			const auto found = a_values.find(a_key);
			return found != a_values.end() ? &found->second : nullptr;
		}

		const settings::Values* FindEntry(const settings::KeyedSection::Entries& a_entries, std::string_view a_key)
		{
			const auto found = a_entries.find(a_key);
			return found != a_entries.end() ? found->second.get() : nullptr;
		}

		std::string ParentKey(const settings::Values& a_entry)
		{
			const auto* parent = Find(a_entry, kParentKey);
			return parent ? std::get<std::string>(*parent) : std::string{};
		}

		settings::StringList TakenRows(const settings::Values& a_entry)
		{
			const auto* names = Find(a_entry, kInheritKey);
			return names ? std::get<settings::StringList>(*names) : settings::StringList{};
		}
	}

	FormEdits& FormEdits::Get()
	{
		static FormEdits edits;
		return edits;
	}

	void FormEdits::Bind()
	{
		// Every feature registers, loaded or not, so its section always exists.
		_feature = FeatureManager::Get().Find("CSEditor");
		if (!_feature) {
			L->error("The CS Editor is not registered; record edits are unavailable");
			return;
		}
		for (const auto* type : { &Weathers(), &Cells(), &LightingTemplates(), &VisualEffects(), &Precipitation() }) {
			auto& store = _stores.emplace_back(*type);
			settings::Section section{
				.path = { "features", _feature->GetConfigKey(), type->section },
				.entryName = engine::NormalizeFormKey,
				.mergeRows = true
			};
			std::ranges::transform(type->fields, std::back_inserter(section.entry), &FormField::view);
			if (type->hasParent) {
				section.entry.push_back(settings::LinkRow({ std::string(kParentKey), "Parent" }));
				section.entry.push_back(settings::NamesRow({ std::string(kInheritKey), "Rows taken from the parent" }));
			}
			store.section.Bind(std::move(section));
			_feature->AddKeyedSection(store.section);
		}
	}

	void FormEdits::Install()
	{
		// ENB keeps every feature off, and the edits with them.
		if (_feature && !compat::Find(*_feature))
			render::RegisterPostSwap([this] { Update(); });
	}

	void FormEdits::OnDataLoaded()
	{
		static LoadGameSink sink;
		if (auto* source = RE::TESLoadGameEvent::GetEventSource())
			source->RegisterSink(&sink);
		else
			L->error("Load game event source is unavailable");
		_dataLoaded = true;
		Reapply();
	}

	FormEdits::Store* FormEdits::FindStore(const FormType& a_type)
	{
		const auto store = std::ranges::find(_stores, &a_type, [](const Store& a_store) { return &a_store.type; });
		return store != _stores.end() ? &*store : nullptr;
	}

	std::optional<FormRecord> FormEdits::Open(const FormType& a_type, RE::TESForm& a_form)
	{
		auto* store = FindStore(a_type);
		auto key = engine::FormKey(&a_form);
		if (!store || key.empty() || !Holds(a_type, &a_form))
			return std::nullopt;
		return FormRecord{ *this, *store, a_form, std::move(key) };
	}

	feature_config::WriteResult FormEdits::Commit(const FormType& a_type)
	{
		_preview.reset();
		feature_config::WriteResult saved;
		if (const auto* store = FindStore(a_type))
			FeatureManager::Get().RecordChange(*_feature, [&] { saved = store->section.Save(); });
		return saved;
	}

	bool FormEdits::Holds(const FormType& a_type, const RE::TESForm* a_form)
	{
		return a_form && a_form->Is(a_type.formType) && (!a_type.hasValues || a_type.hasValues(*a_form));
	}

	std::uint32_t FormEdits::Revision() const noexcept
	{
		return std::accumulate(_stores.begin(), _stores.end(), 0u, [](std::uint32_t a_sum, const Store& a_store) { return a_sum + a_store.section.Revision(); });
	}

	void FormEdits::Update()
	{
		if (!_dataLoaded)
			return;
		// An interior can read its lighting only when the player arrives.
		const auto* player = RE::PlayerCharacter::GetSingleton();
		const auto* cell = player ? player->parentCell : nullptr;
		const bool moved = cell && std::exchange(_cell, cell->GetFormID()) != cell->GetFormID();
		const bool force = _reapply.exchange(false, std::memory_order_acq_rel) || moved;
		const auto revision = Revision();
		bool changed = false;
		if (force || revision != _applied) {
			for (auto& store : _stores)
				changed |= ApplyAll(store, force);
			_applied = revision;
		}
		// A rebuild restarts rain and weather sounds, so a drag waits for its end.
		const bool parts = _parts && _preview != revision && !render::GetFrameState().mainOrLoading && engine::IsFullSky();
		if (parts)
			_parts = false;
		if (changed || parts)
			engine::RefreshFrozenSky(parts);
	}

	std::shared_ptr<const settings::Values> FormEdits::Resolve(const Store& a_store, const settings::KeyedSection::Entries& a_entries, const std::shared_ptr<const settings::Values>& a_entry)
	{
		if (!a_store.type.hasParent || !Find(*a_entry, kInheritKey))
			return a_entry;
		auto values = std::make_shared<settings::Values>(*a_entry);
		for (const auto& field : a_store.type.fields) {
			if (auto value = FromParent(a_store, a_entries, *a_entry, field))
				values->insert_or_assign(field.view.key, std::move(*value));
		}
		return values;
	}

	std::optional<settings::Value> FormEdits::FromParent(const Store& a_store, const settings::KeyedSection::Entries& a_entries, const settings::Values& a_entry, const FormField& a_field, std::size_t a_depth)
	{
		if (a_depth == kMaxParents || !std::ranges::contains(TakenRows(a_entry), a_field.view.key))
			return std::nullopt;
		const auto key = ParentKey(a_entry);
		const auto* form = engine::LookupFormKey(key);
		if (!Holds(a_store.type, form))
			return std::nullopt;
		if (const auto* entry = FindEntry(a_entries, key); entry && settings::KeyedSection::IsEnabled(*entry)) {
			if (auto value = FromParent(a_store, a_entries, *entry, a_field, a_depth + 1))
				return value;
			if (const auto* value = Find(*entry, a_field.view.key))
				return *value;
		}
		return Original(a_store, key, *form, a_field);
	}

	settings::Value FormEdits::Original(const Store& a_store, std::string_view a_key, const RE::TESForm& a_form, const FormField& a_field)
	{
		if (const auto record = a_store.records.find(a_key); record != a_store.records.end()) {
			if (const auto* value = Find(record->second.originals, a_field.view.key))
				return *value;
		}
		return a_field.get(a_form);
	}

	bool FormEdits::ApplyAll(Store& a_store, bool a_force)
	{
		const auto entries = a_store.section.Read();
		for (const auto& key : *entries | std::views::keys)
			a_store.records.try_emplace(key);
		bool changed = false;
		// A record without an entry left gets its values back and is forgotten.
		std::erase_if(a_store.records, [&](auto& a_item) {
			auto& [key, record] = a_item;
			const auto entry = entries->find(key);
			const bool held = entry != entries->end();
			auto edits = held && settings::KeyedSection::IsEnabled(*entry->second) ? Resolve(a_store, *entries, entry->second) : nullptr;
			// An edit of the parent changes this record without a new entry.
			const bool same = edits == record.edits || (edits && record.edits && *edits == *record.edits);
			if (a_force || !same) {
				if (auto* form = engine::LookupFormKey(key); Holds(a_store.type, form))
					changed |= Apply(a_store.type, *form, record, edits.get());
				record.edits = std::move(edits);
			}
			return !held;
		});
		return changed;
	}

	bool FormEdits::Apply(const FormType& a_type, RE::TESForm& a_form, Applied& a_record, const settings::Values* a_edits)
	{
		bool changed = false;
		for (const auto& field : a_type.fields) {
			const auto* edit = a_edits ? Find(*a_edits, field.view.key) : nullptr;
			const auto original = a_record.originals.find(field.view.key);
			if (!edit && original == a_record.originals.end())
				continue;
			auto held = field.get(a_form);
			if (edit && held == *edit)
				continue;
			bool written = edit && field.set(a_form, *edit);
			if (written) {
				if (original == a_record.originals.end())
					a_record.originals.emplace(field.view.key, std::move(held));
			} else if (original != a_record.originals.end()) {
				written = held != original->second && field.set(a_form, original->second);
				a_record.originals.erase(original);
			}
			changed |= written;
			_parts |= written && field.refresh == Refresh::kParts;
		}
		return changed;
	}

	settings::Value FormRecord::Get(const FormField& a_field) const
	{
		const auto entries = _store.section.Read();
		if (const auto* entry = FindEntry(*entries, _key)) {
			if (auto value = FormEdits::FromParent(_store, *entries, *entry, a_field))
				return *std::move(value);
			if (const auto* value = Find(*entry, a_field.view.key))
				return *value;
		}
		return GetInherited(a_field);
	}

	settings::Value FormRecord::GetInherited(const FormField& a_field) const
	{
		if (auto value = _store.section.BaseValue(_key, a_field.view.key))
			return *std::move(value);
		return FormEdits::Original(_store, _key, _form, a_field);
	}

	bool FormRecord::IsEnabled() const
	{
		const auto entries = _store.section.Read();
		const auto* entry = FindEntry(*entries, _key);
		return !entry || settings::KeyedSection::IsEnabled(*entry);
	}

	RE::TESForm* FormRecord::GetParent() const
	{
		const auto entries = _store.section.Read();
		const auto* entry = FindEntry(*entries, _key);
		return entry ? engine::LookupFormKey(ParentKey(*entry)) : nullptr;
	}

	bool FormRecord::IsFromParent(const FormField& a_field) const
	{
		const auto entries = _store.section.Read();
		const auto* entry = FindEntry(*entries, _key);
		return entry && GetParent() && std::ranges::contains(TakenRows(*entry), a_field.view.key);
	}

	void FormRecord::Put(toml::table& a_entry, const FormField& a_field, const settings::Value& a_value) const
	{
		if (a_value == GetInherited(a_field))
			a_entry.erase(a_field.view.key);
		else
			settings::WriteValue(a_entry, a_field.view.key, a_value);
	}

	void FormRecord::PutLink(toml::table& a_entry, std::string_view a_key, const settings::Value& a_value) const
	{
		const auto field = std::ranges::find(_store.section.Describe().entry, a_key, &settings::FieldView::key);
		if (a_value == _store.section.BaseValue(_key, a_key).value_or(field->defaultValue))
			a_entry.erase(a_key);
		else
			settings::WriteValue(a_entry, a_key, a_value);
	}

	bool FormRecord::Preview(const FormField& a_field, const settings::Value& a_value, std::string& a_error)
	{
		auto entry = Entry();
		Put(entry, a_field, a_value);
		if (!_store.section.Set(_key, &entry, a_error))
			return false;
		_edits._preview = _edits.Revision();
		return true;
	}

	feature_config::WriteResult FormRecord::Save(const toml::table* a_entry)
	{
		std::string error;
		if (!_store.section.Set(_key, a_entry, error))
			return { false, std::move(error) };
		return _edits.Commit(_store.type);
	}

	feature_config::WriteResult FormRecord::SetEnabled(bool a_enabled)
	{
		auto entry = Entry();
		entry.insert_or_assign(settings::kEnabledKey, a_enabled);
		return Save(&entry);
	}

	feature_config::WriteResult FormRecord::Reset()
	{
		return Save(nullptr);
	}

	feature_config::WriteResult FormRecord::CopyFrom(const RE::TESForm& a_source)
	{
		if (!FormEdits::Holds(_store.type, &a_source))
			return { false, "The other record has no values of this type." };
		auto entry = Entry();
		for (const auto& field : _store.type.fields)
			Put(entry, field, field.get(a_source));
		// A row taken from the parent would hide the copy.
		if (_store.type.hasParent)
			PutLink(entry, kInheritKey, settings::StringList{});
		return Save(&entry);
	}

	feature_config::WriteResult FormRecord::SetParent(const RE::TESForm* a_parent)
	{
		const auto parent = engine::FormKey(a_parent);
		const auto entries = _store.section.Read();
		auto next = parent;
		for (std::size_t i = 0; i < kMaxParents && !next.empty(); ++i) {
			if (next == _key)
				return { false, "That record already uses this one as its parent." };
			const auto* above = FindEntry(*entries, next);
			next = above ? ParentKey(*above) : std::string{};
		}
		auto entry = Entry();
		PutLink(entry, kParentKey, parent);
		if (parent.empty())
			PutLink(entry, kInheritKey, settings::StringList{});
		return Save(&entry);
	}

	feature_config::WriteResult FormRecord::SetFromParent(const FormField* a_field, bool a_taken)
	{
		settings::StringList names;
		for (const auto& field : _store.type.fields) {
			if (!a_field || a_field == &field ? a_taken : IsFromParent(field))
				names.push_back(field.view.key);
		}
		auto entry = Entry();
		PutLink(entry, kInheritKey, names);
		return Save(&entry);
	}
}
