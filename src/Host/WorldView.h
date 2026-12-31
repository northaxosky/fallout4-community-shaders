#pragma once

#include <DearModdingUI/UI.h>

#include <cmath>
#include <limits>
#include <memory>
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

		// The item nearest to the click, null without one. a_position gives an item's
		// optional world position; a_items refers to items that outlive the call.
		template <class Items, class Position>
		auto FindClicked(const Items& a_items, Position a_position) const -> decltype(std::addressof(*a_items.begin()))
		{
			decltype(std::addressof(*a_items.begin())) nearest = nullptr;
			float least = std::numeric_limits<float>::max();
			for (const auto& item : a_items) {
				const auto position = click ? a_position(item) : std::nullopt;
				const auto at = position ? Project(*position) : std::nullopt;
				const float distance = at ? std::hypot(at->x - click->x, at->y - click->y) : least;
				if (distance < least) {
					least = distance;
					nearest = std::addressof(item);
				}
			}
			return nearest;
		}
	};
}
