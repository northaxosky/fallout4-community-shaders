#pragma once

#include <DearModdingUI/Client.h>

#include <functional>
#include <string>

namespace cs::host
{
	// Works while its feature is healthy.
	struct FeatureHotkey
	{
		const char* id;
		const char* name;
		std::string chord;
		std::function<void()> press;
		dmui::ActionContext context = dmui::ActionContext::kHostInputInactive;
	};

	// A window of its own that a feature shows over the game.
	struct FeatureWindow
	{
		// The host saves the player's placement under this.
		std::string pageId;
		std::string title;
		// Shows and hides it.
		FeatureHotkey hotkey;
		std::function<bool()> shown;
		std::function<dmui::OverlayOptions()> options;
		std::function<void()> draw;

		// Only a window with controls sets these. Opening the menu closes it.
		std::function<bool()> canOpen;
		std::function<void()> open;
		std::function<bool()> wantsInput;
		// Escape, a load or a failure ended the input it wanted.
		std::function<void()> close;
	};
}
