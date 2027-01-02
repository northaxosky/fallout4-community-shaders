#pragma once

#include "Host/WorldView.h"
#include "LightAccess.h"
#include "LightEdits.h"
#include "Menu/EditSession.h"

#include <optional>
#include <string>
#include <vector>

namespace cs::features::light_limit_fix
{
	// The Lights page of the CS Editor.
	class LightEditor
	{
	public:
		explicit LightEditor(LightEdits& a_edits) :
			_edits(a_edits) {}

		void Draw(const std::optional<host::WorldView>& a_view, ui::EditSession& a_edits);

	private:
		void DrawView(bool a_inWindow);
		void DrawFilter();
		bool IsListed(const RuntimeLightData& a_data) const;
		void DrawSwitch(const LightKey& a_light);
		// Marks every light over the game; a click picks the nearest mark.
		void DrawMarkers(const host::WorldView& a_view, const std::vector<TrackedLight>& a_lights);
		void DrawTable(const std::vector<TrackedLight>& a_lights);
		void DrawSelection(const std::vector<TrackedLight>& a_lights, ui::EditSession& a_edits);
		void DrawSelected(const TrackedLight& a_light, ui::EditSession& a_edits);
		// The entry the edits go to; empty identity when neither can be saved.
		LightDefinition DrawScope(const TrackedLight& a_light);
		// Draws every row; true once an edit is finished.
		bool DrawFields(const TrackedLight& a_light, bool a_placed, const AuthoredLight& a_shown, AuthoredLight& a_own);

		LightEdits& _edits;
		LightView _view;
		LightKey _selected;
		dmui::TextInputValue _search;
		bool _shadowsOnly = false;
		bool _wholeForm = false;
		bool _showMarkers = true;
	};
}
