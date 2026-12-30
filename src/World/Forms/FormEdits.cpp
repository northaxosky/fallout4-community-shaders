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

		const settings::Value* Find(const settings::Values& a_values, std::string_view a_key)
		{
			const auto found = a_values.find(a_key);
			return found != a_values.end() ? &found->second : nullptr;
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

	std::vector<const FormType*> FormEdits::GetTypes() const
	{
		return _stores | std::views::transform([](const Store& a_store) { return &a_store.type; }) | std::ranges::to<std::vector>();
	}

	std::optional<FormRecord> FormEdits::Open(const FormType& a_type, RE::TESForm& a_form)
	{
		const auto store = std::ranges::find(_stores, &a_type, [](const Store& a_store) { return &a_store.type; });
		auto key = engine::FormKey(&a_form);
		if (store == _stores.end() || key.empty() || !Holds(a_type, &a_form))
			return std::nullopt;
		return FormRecord{ *this, *store, a_form, std::move(key) };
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
			auto edits = held && settings::KeyedSection::IsEnabled(*entry->second) ? entry->second : nullptr;
			if (a_force || edits != record.edits) {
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
		if (const auto entry = entries->find(_key); entry != entries->end()) {
			if (const auto* value = Find(*entry->second, a_field.view.key))
				return *value;
		}
		return GetInherited(a_field);
	}

	settings::Value FormRecord::GetInherited(const FormField& a_field) const
	{
		if (auto value = _store.section.BaseValue(_key, a_field.view.key))
			return *std::move(value);
		if (const auto record = _store.records.find(_key); record != _store.records.end()) {
			if (const auto* value = Find(record->second.originals, a_field.view.key))
				return *value;
		}
		return a_field.get(_form);
	}

	bool FormRecord::IsEnabled() const
	{
		const auto entries = _store.section.Read();
		const auto entry = entries->find(_key);
		return entry == entries->end() || settings::KeyedSection::IsEnabled(*entry->second);
	}

	void FormRecord::Put(toml::table& a_entry, const FormField& a_field, const settings::Value& a_value) const
	{
		if (a_value == GetInherited(a_field))
			a_entry.erase(a_field.view.key);
		else
			settings::WriteValue(a_entry, a_field.view.key, a_value);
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

	feature_config::WriteResult FormRecord::Commit()
	{
		_edits._preview.reset();
		feature_config::WriteResult saved;
		FeatureManager::Get().RecordChange(*_edits._feature, [&] { saved = _store.section.Save(); });
		return saved;
	}

	feature_config::WriteResult FormRecord::Save(const toml::table* a_entry)
	{
		std::string error;
		if (!_store.section.Set(_key, a_entry, error))
			return { false, std::move(error) };
		return Commit();
	}

	feature_config::WriteResult FormRecord::SetEnabled(bool a_enabled)
	{
		auto entry = Entry();
		entry.insert_or_assign(settings::kEnabledKey, a_enabled);
		return Save(&entry);
	}

	feature_config::WriteResult FormRecord::Reset(const FormField& a_field)
	{
		auto entry = Entry();
		entry.erase(a_field.view.key);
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
		return Save(&entry);
	}
}
