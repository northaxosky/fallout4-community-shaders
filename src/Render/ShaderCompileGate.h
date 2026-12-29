#pragma once

#include "Render/ShaderCompileBatch.h"

#include <chrono>
#include <cstddef>

namespace cs::engine
{
	// Also the overlay reveal delay: a fast warm cache never holds or shows.
	inline constexpr std::chrono::milliseconds kShaderCompileHoldDelay{ 1000 };

	[[nodiscard]] constexpr bool BatchHoldsLoads(const ShaderCompileBatch& a_batch) noexcept
	{
		return a_batch.active && a_batch.duration >= kShaderCompileHoldDelay;
	}

	// Logs one summary line per finished compile batch; call once at startup.
	void InstallShaderCompileSummaryLog();

	// Defers MainMenu loads while shaders compile; call once during plugin load.
	void InstallShaderCompileLoadGate();

	// False when background_compilation lets play start while shaders compile.
	[[nodiscard]] bool ShaderCompileBlocksPlay();

	// Compiles to run at once; few in play or background mode to avoid stutter.
	[[nodiscard]] std::size_t ShaderCompileConcurrency(bool a_inGame);

	// True while MainMenu loads are deferred; fails open when quitting.
	[[nodiscard]] bool ShaderCompileHoldsLoads();

	// True while the main menu waits; Escape then unlocks loading for the session.
	[[nodiscard]] bool ShaderCompileHoldsMainMenu();

	// Frame thread; cancels pending compiles once the game is quitting.
	void StopShaderCompileOnQuit() noexcept;
}
