#include "Menu/EditSession.h"

#include "Menu/Menu.h"

#include <utility>

namespace cs::ui
{
	void EditSession::Update(const std::string& a_id, EditResult a_edit, const Preview& a_preview, Save a_save)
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
			Menu::ShowToast(a_saved.error, 6.0, DMUI_STATUS_SEVERITY_ERROR);
	}
}
