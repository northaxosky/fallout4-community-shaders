#pragma once

#include <DearModdingUI/UI.h>

#include <optional>

namespace RE
{
	class NiPoint3;
}

namespace cs::host
{
	// The game picture around an editor window, in screen pixels.
	struct WorldView
	{
		dmui::ui::Vec2 size;
		// Where the mouse clicked the game this frame.
		std::optional<dmui::ui::Vec2> click;

		// Null for a point behind the camera.
		std::optional<dmui::ui::Vec2> Project(const RE::NiPoint3& a_point) const;
	};
}
