#pragma once

#include "Feature.h"
#include "Menu/SettingField.h"
#include "Settings/FeatureConfig.h"
#include "Utils/UndoHistory.h"

#include <functional>
#include <map>
#include <string>
#include <utility>

namespace cs::ui
{
	// Shows edits live and saves each once it ends. Main thread only.
	class EditSession
	{
	public:
		using Preview = std::function<bool(std::string& a_error)>;
		using Save = std::function<feature_config::WriteResult()>;

		// For each control drawn, by what it edits; a_save can run on a later frame.
		void Update(const std::string& a_id, EditResult a_edit, const Preview& a_preview, Save a_save);
		// Once per frame after the page: an edit without a drawn control is over.
		void SaveUndrawn();
		// Shows why a change was not saved, if so.
		static void Report(const feature_config::WriteResult& a_saved);

		// Saves a_shown as one undo step, which a_label names. a_saved reads the saved
		// value; a_save saves a value and shows it.
		template <class Value>
		static feature_config::WriteResult Commit(std::string a_label, std::function<Value()> a_saved, std::function<util::UndoHistory::Result(const Value&)> a_save, const Value& a_shown)
		{
			if (a_saved() == a_shown)
				return { .success = true };
			util::UndoHistory::Target target{
				.label = std::move(a_label),
				.capture = [a_saved] { return util::UndoHistory::Capture(a_saved()); },
				.restore = [a_save](const util::UndoHistory::Snapshot& a_snapshot) { return a_save(util::UndoHistory::Get<Value>(a_snapshot)); }
			};
			util::UndoHistory::Result saved;
			FeatureManager::Get().History().Change(std::move(target), [&] { saved = a_save(a_shown); });
			if (!saved)
				return { false, std::move(saved.error()) };
			return { .success = true };
		}

	private:
		struct Unsaved
		{
			Save save;
			bool drawn = true;
		};
		std::map<std::string, Unsaved> _unsaved;
	};
}
