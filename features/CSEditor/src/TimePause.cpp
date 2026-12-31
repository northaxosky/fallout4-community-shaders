#include "TimePause.h"

#include "World/GameTime.h"

#include <utility>

namespace cs::features::cs_editor
{
	void TimePause::Update(bool a_editing)
	{
		if (std::exchange(_editing, a_editing) == a_editing)
			return;
		if (a_editing) {
			_owned = !engine::IsGameTimePaused();
			if (_owned)
				engine::PauseGameTime();
		} else if (std::exchange(_owned, false)) {
			engine::ResumeGameTime();
		}
	}

	void TimePause::Release()
	{
		if (_owned)
			Update(false);
	}

	bool TimePause::IsPlayerPause() const
	{
		return !_owned && engine::IsGameTimePaused();
	}
}
