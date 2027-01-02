#include "Host/ShaderCompileOverlay.h"

#include "Menu/UI.h"
#include "Render/Engine.h"
#include "Render/ShaderVariantCompilation.h"
#include "Utils/CSUtil.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace cs::host
{
	ShaderCompilePresentation ShaderCompileOverlayModel::Update(
		const engine::ShaderCompileBatch& a_batch,
		Clock::time_point a_now) noexcept
	{
		if (a_batch.active) {
			_revealed = _revealed || engine::BatchHoldsLoads(a_batch);
			if (_revealed) {
				_readyUntil.reset();
				return { ShaderCompilePhase::kCompiling, a_batch };
			}
		} else if (_revealed) {
			_revealed = false;
			_readyUntil = a_now + std::chrono::milliseconds{ 4000 };
			_finished = a_batch;
		}
		if (_readyUntil && a_now < *_readyUntil)
			return { ShaderCompilePhase::kReady, _finished };
		_readyUntil.reset();
		return {};
	}

	std::size_t ShaderCompileOverlay::FailedShaders()
	{
		return engine::FailedShaderVariants() + util::FailedShaderCount();
	}

	bool ShaderCompileOverlay::Observe() noexcept
	{
		_failed = hideFailures ? 0 : FailedShaders();
		// Idle and hidden: no batch can have changed the presentation.
		if (_presentation.phase != ShaderCompilePhase::kHidden || engine::IsShaderCompileBatchActive())
			_presentation = _model.Update(engine::GetShaderCompileBatch(), ShaderCompileOverlayModel::Clock::now());
		return _failed || _presentation.phase != ShaderCompilePhase::kHidden;
	}

	void ShaderCompileOverlay::Draw() const
	{
		if (_presentation.phase != ShaderCompilePhase::kHidden)
			DrawProgress();
		if (_failed)
			ui::Text(std::format("{} shader{} failed to compile. Reinstall Community Shaders, or see its log. Home can hide this message.", _failed, _failed == 1 ? "" : "s"),
				{ .tone = ui::Tone::kError, .wrap = true });
	}

	void ShaderCompileOverlay::DrawProgress() const
	{
		const auto& batch = _presentation.batch;
		const double seconds = std::chrono::duration<double>(batch.duration).count();
		const bool ready = _presentation.phase == ShaderCompilePhase::kReady;
		const auto done = batch.FinishedTasks();
		float fraction = 1.0f;
		if (!ready)
			fraction = batch.totalTasks ? std::min(1.0f, static_cast<float>(done) / static_cast<float>(batch.totalTasks)) : 0.0f;

		if (const ui::Layout line{ "status", { ui::Fit(), ui::Fill() } }; line) {
			line.Next();
			ui::Text(ready ? "Shaders ready:" : "Compiling shaders:", { .tone = ready ? ui::Tone::kSuccess : ui::Tone::kInherit });
			line.Next();
			const auto progress = ready ? std::format("{} compiled", batch.CompiledTasks()) : std::format("{} / {}", done, batch.totalTasks);
			ui::Text(std::format("{}, {} cache hits, {:.1f} s", progress, batch.cacheHits, seconds), { .tone = ui::Tone::kDisabled });
		}
		ui::ProgressBar(fraction, { .overlayText = std::format("{:.0f}%", fraction * 100.0f), .tone = ui::Tone::kSuccess });
		if (engine::ShaderCompileHoldsMainMenu())
			ui::Text("Press Esc to play now. Unfinished effects look like the base game until they are ready.", { .tone = ui::Tone::kDisabled });
	}

	dmui::OverlayOptions ShaderCompileOverlay::Options() noexcept
	{
		constexpr float kWidthFraction = 0.4f;
		constexpr float kMinWidth = 640.0f;
		constexpr float kMargin = 20.0f;

		// Rebuilt each frame, so a resolution change re-centers via the offset.
		const auto* state = engine::GetGraphicsState();
		const float display = state ? static_cast<float>(state->screenWidth) : 0.0f;
		const float width = display > 0.0f ?
		                        std::min(std::max(display * kWidthFraction, kMinWidth), display - 2.0f * kMargin) :
		                        kMinWidth;
		const float left = display > 0.0f ? std::floor((display - width) * 0.5f) : kMargin;
		return {
			.anchor = dmui::Anchor::kScreenPosition,
			.measure = dmui::Measure::kPixels,
			.offset = { left, kMargin },
			.size = { width, 0.0f },
			.opacity = 0.85f
		};
	}
}
