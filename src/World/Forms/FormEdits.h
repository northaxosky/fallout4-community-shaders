#pragma once

#include "Settings/KeyedSection.h"
#include "World/Forms/FormField.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace cs
{
	class Feature;
}

namespace cs::forms
{
	class FormRecord;

	// Main thread only. Keeps the saved edits in the game's forms.
	class FormEdits
	{
	public:
		static FormEdits& Get();

		// Stores the edits under the CS Editor; before FeatureManager::BuildRegistry.
		void Bind();
		// Before the frame boundary installs.
		void Install();
		void OnDataLoaded();
		// Any thread: writes every edit again at the next frame boundary.
		void Reapply() noexcept { _reapply.store(true, std::memory_order_release); }

		// Null for a form without a plugin or values. Never store it.
		std::optional<FormRecord> Open(const FormType& a_type, RE::TESForm& a_form);
		// Saves what FormRecord::Preview changed as one undo step.
		feature_config::WriteResult Commit(const FormType& a_type);

	private:
		friend class FormRecord;

		struct Applied
		{
			// The record's own values of the rows that an edit replaced.
			settings::Values originals;
			std::shared_ptr<const settings::Values> edits;
		};
		struct Store
		{
			const FormType& type;
			settings::KeyedSection section;
			std::map<std::string, Applied, std::less<>> records;
		};

		Store* FindStore(const FormType& a_type);
		void Update();
		static bool Holds(const FormType& a_type, const RE::TESForm* a_form);
		// The entry with the rows that it takes from its parent.
		static std::shared_ptr<const settings::Values> Resolve(const Store& a_store, const settings::KeyedSection::Entries& a_entries, const std::shared_ptr<const settings::Values>& a_entry);
		// Null while the entry does not take the row from a parent.
		static std::optional<settings::Value> FromParent(const Store& a_store, const settings::KeyedSection::Entries& a_entries, const settings::Values& a_entry, const FormField& a_field, std::size_t a_depth = 0);
		// The record's own value, before any edit.
		static settings::Value Original(const Store& a_store, std::string_view a_key, const RE::TESForm& a_form, const FormField& a_field);
		bool ApplyAll(Store& a_store, bool a_force);
		bool Apply(const FormType& a_type, RE::TESForm& a_form, Applied& a_record, const settings::Values* a_edits);
		std::uint32_t Revision() const noexcept;

		Feature* _feature = nullptr;
		// Sections never move once bound.
		std::deque<Store> _stores;
		std::atomic_bool _reapply{ false };
		bool _dataLoaded = false;
		// The sky must rebuild its parts.
		bool _parts = false;
		std::uint32_t _applied = 0;
		RE::TESFormID _cell = 0;
		// The revision of an edit that is not finished yet.
		std::optional<std::uint32_t> _preview;
	};

	// One record as an editor sees it, for one draw.
	class FormRecord
	{
	public:
		const std::string& GetKey() const noexcept { return _key; }

		// The value with every edit, applied or switched off.
		settings::Value Get(const FormField& a_field) const;
		// The value without the player's edit: the presets' or the record's.
		settings::Value GetInherited(const FormField& a_field) const;
		// The player edited the row, or anything in the record.
		bool IsOwn(const FormField& a_field) const { return _store.section.IsOwn(_key, a_field.view.key); }
		bool IsOwn() const { return _store.section.IsOwn(_key); }
		// The player or an enabled preset edits the record.
		bool HasEdits() const { return _store.section.Read()->contains(_key); }
		// Off shows the record without its edits.
		bool IsEnabled() const;

		RE::TESForm* GetParent() const;
		bool IsFromParent(const FormField& a_field) const;

		// Shows at the next frame without saving; FormEdits::Commit ends it.
		bool Preview(const FormField& a_field, const settings::Value& a_value, std::string& a_error);

		// Each saves at once, as one undo step.
		feature_config::WriteResult SetEnabled(bool a_enabled);
		feature_config::WriteResult Reset();
		// Null clears it. Refuses a parent that already takes rows from this one.
		feature_config::WriteResult SetParent(const RE::TESForm* a_parent);
		// Null means every row.
		feature_config::WriteResult SetFromParent(const FormField* a_field, bool a_taken);
		// Takes every row of another record of the type.
		feature_config::WriteResult CopyFrom(const RE::TESForm& a_source);

	private:
		friend class FormEdits;
		FormRecord(FormEdits& a_edits, FormEdits::Store& a_store, RE::TESForm& a_form, std::string a_key) :
			_edits(a_edits), _store(a_store), _form(a_form), _key(std::move(a_key)) {}

		void Put(toml::table& a_entry, const FormField& a_field, const settings::Value& a_value) const;
		// Writes the parent or the names of the rows taken from it.
		void PutLink(toml::table& a_entry, std::string_view a_key, const settings::Value& a_value) const;
		toml::table Entry() const { return _store.section.Get(_key).value_or(toml::table{}); }
		feature_config::WriteResult Save(const toml::table* a_entry);

		FormEdits& _edits;
		FormEdits::Store& _store;
		RE::TESForm& _form;
		std::string _key;
	};
}
