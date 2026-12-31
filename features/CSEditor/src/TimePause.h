#pragma once

namespace cs::features::cs_editor
{
	// Stops the clock while a period is edited; the player's pause stays.
	class TimePause
	{
	public:
		// Every frame, with whether a period is being edited.
		void Update(bool a_editing);
		// Ends our own pause; the next Update pauses again while editing.
		void Release();

		bool IsPlayerPause() const;
		// The player decided on time, so the end of the edit leaves it alone.
		void Claim() noexcept { _owned = false; }

	private:
		bool _editing = false;
		bool _owned = false;
	};
}
