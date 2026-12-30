#include "LightEdits.h"

#include "Feature.h"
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
		feature_config::WriteResult saved{ .success = true };
		if (_live == _saved)
			return saved;
		util::UndoHistory::Target target{
			.label = std::move(a_label),
			.capture = [this] { return util::UndoHistory::Capture(_saved); },
			.restore = [this](const util::UndoHistory::Snapshot& a_snapshot) -> util::UndoHistory::Result {
				const auto& definitions = util::UndoHistory::Get<Definitions>(a_snapshot);
				if (auto restored = Save(definitions); !restored)
					return std::unexpected(std::move(restored.error));
				Preview(definitions);
				return {};
			}
		};
		FeatureManager::Get().History().Change(std::move(target), [&] { saved = Save(_live); });
		return saved;
	}
}
