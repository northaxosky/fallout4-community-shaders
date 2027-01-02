#pragma once

#include "Render/ShaderCompileGate.h"

#include <DearModdingUI/Client.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace cs::host
{
	enum class ShaderCompilePhase : std::uint8_t
	{
		kHidden,
		kCompiling,
		kReady
	};

	struct ShaderCompilePresentation
	{
		ShaderCompilePhase phase{ ShaderCompilePhase::kHidden };
		engine::ShaderCompileBatch batch;
	};

	class ShaderCompileOverlayModel
	{
	public:
		using Clock = std::chrono::steady_clock;

		[[nodiscard]] ShaderCompilePresentation Update(
			const engine::ShaderCompileBatch& a_batch,
			Clock::time_point a_now) noexcept;

	private:
		bool _revealed{};
		std::optional<Clock::time_point> _readyUntil;
		engine::ShaderCompileBatch _finished;
	};

	// Compile progress and failed shaders; frame thread only.
	class ShaderCompileOverlay
	{
	public:
		[[nodiscard]] bool Observe() noexcept;
		void Draw() const;
		[[nodiscard]] static dmui::OverlayOptions Options() noexcept;
		// Shaders that failed and are not running.
		[[nodiscard]] static std::size_t FailedShaders();

		// Lasts until the game closes.
		static inline bool hideFailures = false;

	private:
		void DrawProgress() const;

		ShaderCompileOverlayModel _model;
		ShaderCompilePresentation _presentation;
		std::size_t _failed = 0;
	};
}
