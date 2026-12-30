#include "EditSession.h"

#include "Menu/Menu.h"

#include <utility>

namespace cs::features::cs_editor
{
	void EditSession::Update(const std::string& a_id, ui::EditResult a_edit, const Preview& a_preview, Save a_save)
	{
		if (a_edit.changed) {
			std::string error;
			if (!a_preview(error)) {
				Report({ false, std::move(error) });
				return;
			}
			_unsaved.insert_or_assign(a_id, Unsaved{ std::move(a_save) });
		}
		const auto edit = _unsaved.find(a_id);
		if (edit == _unsaved.end())
			return;
		edit->second.drawn = true;
		// A released slider completes on a later frame than its last change.
		if (a_edit.completed)
			Report(_unsaved.extract(edit).mapped().save());
	}

	void EditSession::SaveUndrawn()
	{
		std::erase_if(_unsaved, [](auto& a_edit) {
			if (std::exchange(a_edit.second.drawn, false))
				return false;
			Report(a_edit.second.save());
			return true;
		});
	}

	void EditSession::Report(const feature_config::WriteResult& a_saved)
	{
		if (!a_saved)
			Menu::ShowToast(a_saved.error, 6.0, DMUI_STATUS_SEVERITY_ERROR, "CS Editor");
	}

	ui::EditResult EditValue(const settings::FieldView& a_field, settings::Value& a_value)
	{
		const ui::FieldSpec spec{ a_field.key };
		const std::string hidden = "##" + a_field.key;
		return std::visit([&](auto& a_v) -> ui::EditResult {
			using T = std::remove_cvref_t<decltype(a_v)>;
			if constexpr (std::same_as<T, std::string> || std::same_as<T, settings::Float2> || std::same_as<T, settings::Float8> || std::same_as<T, settings::StringList>) {
				dmui::ui::TextDisabled("Not editable here");
				return {};
			} else {
				return ui::EditControl(hidden.c_str(), spec, a_v, EditRange<T>(a_field));
			}
		},
			a_value);
	}
}
