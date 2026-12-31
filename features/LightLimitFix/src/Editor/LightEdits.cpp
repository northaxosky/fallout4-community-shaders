#include "LightEdits.h"

#include "Menu/EditSession.h"
#include "Render/FrameDispatcher.h"

namespace cs::features::light_limit_fix
{
	void LightEdits::Load(Definitions a_saved, std::string a_error)
	{
		_live = _saved = std::move(a_saved);
		_error = std::move(a_error);
	}

	void LightEdits::Preview(Definitions a_definitions)
	{
		_live = std::move(a_definitions);
		render::PostToFrame([this] { _apply(_live); });
	}

	feature_config::WriteResult LightEdits::Save(const Definitions& a_definitions)
	{
		feature_config::WriteResult saved;
		saved.success = SaveEditorLights(_directory, a_definitions, saved.error);
		if (saved)
			_saved = a_definitions;
		return saved;
	}

	feature_config::WriteResult LightEdits::Commit(std::string a_label)
	{
		return ui::EditSession::Commit<Definitions>(
			std::move(a_label), [this] { return _saved; },
			[this](const Definitions& a_definitions) -> util::UndoHistory::Result {
				if (auto saved = Save(a_definitions); !saved)
					return std::unexpected(std::move(saved.error));
				Preview(a_definitions);
				return {};
			},
			_live);
	}
}
