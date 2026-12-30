#include "LightEdits.h"

#include "Feature.h"
#include "Menu/Menu.h"

namespace cs::features::light_limit_fix
{
	void LightEdits::Load(Definitions a_saved, std::string a_error)
	{
		_live = _saved = std::move(a_saved);
		_error = std::move(a_error);
	}

	void LightEdits::Preview(Definitions a_definitions, std::string a_label)
	{
		_label = std::move(a_label);
		_live = std::move(a_definitions);
		_apply(_live);
	}

	bool LightEdits::Save(const Definitions& a_definitions, std::string& a_error)
	{
		if (!SaveEditorLights(_directory, a_definitions, a_error))
			return false;
		_saved = a_definitions;
		return true;
	}

	void LightEdits::Commit()
	{
		if (_live == _saved)
			return;
		util::UndoHistory::Target target{
			.label = _label,
			.capture = [this] { return util::UndoHistory::Capture(_saved); },
			.restore = [this](const util::UndoHistory::Snapshot& a_snapshot) -> util::UndoHistory::Result {
				const auto& definitions = util::UndoHistory::Get<Definitions>(a_snapshot);
				if (std::string error; !Save(definitions, error))
					return std::unexpected(std::move(error));
				Preview(definitions, {});
				return {};
			}
		};
		std::string error;
		FeatureManager::Get().History().Change(std::move(target), [&] { Save(_live, error); });
		if (!error.empty())
			Menu::ShowToast(error, 6.0, DMUI_STATUS_SEVERITY_ERROR, "Light Editor");
	}
}
