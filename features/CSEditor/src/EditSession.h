#pragma once

#include "Menu/SettingWidgets.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsMetadata.h"

#include <functional>
#include <map>
#include <string>
#include <variant>

namespace cs::features::cs_editor
{
	// Shows edits live and saves each once it ends. Main thread only.
	class EditSession
	{
	public:
		using Preview = std::function<bool(std::string& a_error)>;
		using Save = std::function<feature_config::WriteResult()>;

		// Call for each control drawn; a_id names what it edits. a_save must not
		// need the frame's state, because it can run on a later one.
		void Update(const std::string& a_id, ui::EditResult a_edit, const Preview& a_preview, Save a_save);
		// Once per frame after the page: an edit whose control was not drawn is
		// over, for example because its section or the menu closed.
		void SaveUndrawn();
		// Shows why a change was not saved, if so.
		static void Report(const feature_config::WriteResult& a_saved);

	private:
		struct Unsaved
		{
			Save save;
			bool drawn = true;
		};
		std::map<std::string, Unsaved> _unsaved;
	};

	// The slider bounds of a field.
	template <class T>
	settings::Range<T> EditRange(const settings::FieldView& a_field)
	{
		const auto& min = a_field.editMinimum ? a_field.editMinimum : a_field.minimum;
		const auto& max = a_field.editMaximum ? a_field.editMaximum : a_field.maximum;
		settings::Range<T> range;
		if (min && std::holds_alternative<T>(*min))
			range.min = std::get<T>(*min);
		if (max && std::holds_alternative<T>(*max))
			range.max = std::get<T>(*max);
		return range;
	}

	// The control of a number, toggle or vector.
	ui::EditResult EditValue(const settings::FieldView& a_field, settings::Value& a_value);
}
