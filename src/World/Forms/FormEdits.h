#pragma once

#include "Settings/KeyedSection.h"
#include "World/Forms/FormField.h"

#include <atomic>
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

	// Writes the saved record edits into the game's forms, and puts each value
	// back when its edit goes. Works without the CS Editor. Main thread only.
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

		// Null for another type, a form that no plugin holds or one without values.
		// Never store it.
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

		// Shows at the next frame without saving; FormEdits::Commit ends it.
		bool Preview(const FormField& a_field, const settings::Value& a_value, std::string& a_error);

		// Each saves at once, as one undo step.
		feature_config::WriteResult SetEnabled(bool a_enabled);
		feature_config::WriteResult Reset();
		// Takes every row of another record of the type.
		feature_config::WriteResult CopyFrom(const RE::TESForm& a_source);

	private:
		friend class FormEdits;
		FormRecord(FormEdits& a_edits, FormEdits::Store& a_store, RE::TESForm& a_form, std::string a_key) :
			_edits(a_edits), _store(a_store), _form(a_form), _key(std::move(a_key)) {}

		void Put(toml::table& a_entry, const FormField& a_field, const settings::Value& a_value) const;
		toml::table Entry() const { return _store.section.Get(_key).value_or(toml::table{}); }
		feature_config::WriteResult Save(const toml::table* a_entry);

		FormEdits& _edits;
		FormEdits::Store& _store;
		RE::TESForm& _form;
		std::string _key;
	};
}
