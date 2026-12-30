#pragma once

#include <DearModdingUI/API.h>

#include <functional>
#include <string>

namespace cs::host
{
	// A window of its own that a feature shows over the game.
	struct FeatureWindow
	{
		struct Hotkey
		{
			const char* id;
			const char* displayName;
			std::string chord;
			DMUI_HotkeyContextPolicy context = DMUI_HOTKEY_CONTEXT_HOST_INPUT_INACTIVE;
		};

		// Names the window in the log.
		const char* name;
		// The host saves the player's placement under this.
		std::string pageId;
		std::string title;
		Hotkey hotkey;
		// What the hotkey does.
		std::function<void()> toggle;
		std::function<bool()> shown;
		std::function<DMUI_ManagedOverlayOptions()> options;
		std::function<void()> draw;

		// Only a window with controls sets both. The open menu hides it.
		std::function<bool()> wantsInput;
		// Escape, a load or a failure ended the input it wanted.
		std::function<void()> close;
	};
}
