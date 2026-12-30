#pragma once

#include <DearModdingUI/API.h>

#include <functional>
#include <string>

namespace cs::host
{
	// Works while its feature is healthy.
	struct FeatureHotkey
	{
		// For the log.
		const char* name;
		const char* id;
		const char* displayName;
		std::string chord;
		std::function<void()> press;
		DMUI_HotkeyContextPolicy context = DMUI_HOTKEY_CONTEXT_HOST_INPUT_INACTIVE;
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
		std::function<DMUI_ManagedOverlayOptions()> options;
		std::function<void()> draw;

		// Only a window with controls sets both. The open menu hides it.
		std::function<bool()> wantsInput;
		// Escape, a load or a failure ended the input it wanted.
		std::function<void()> close;
	};
}
