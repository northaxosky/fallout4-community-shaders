#pragma once

#include "Menu/SettingField.h"
#include "Settings/FeatureConfig.h"

#include <functional>
#include <map>
#include <string>

namespace cs::ui
{
	// Shows edits live and saves each once it ends. Main thread only.
	class EditSession
	{
	public:
		using Preview = std::function<bool(std::string& a_error)>;
		using Save = std::function<feature_config::WriteResult()>;

		// Call for each control drawn; a_id names what it edits. a_save must not
		// need the frame's state, because it can run on a later one.
		void Update(const std::string& a_id, EditResult a_edit, const Preview& a_preview, Save a_save);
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
}
