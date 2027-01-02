#include "FrameRecorder.h"

#include "Render/FrameDispatcher.h"
#include "Render/FrameProfiler.h"
#include "Render/FrameState.h"
#include "Render/ShaderVariantCompilation.h"
#include "Render/TemporalPipeline.h"
#include "World/LoadedCells.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <optional>
#include <utility>

namespace cs::features::remote_control::frame_recorder
{
	namespace
	{
		namespace profiling = render::profiling;

		// How long the end waits for the last GPU results.
		constexpr std::uint32_t kDrainSteps = 30;

		struct AwaitedFrame
		{
			std::uint64_t next = 0;  // the profiler's frame index after it
			std::size_t index = 0;   // into Recording::frames
		};

		// Exists only while recording.
		struct Session
		{
			std::size_t limit = 0;
			bool stopping = false;
			std::uint32_t drainSteps = 0;
			std::uint64_t sequence = 0;
			std::uint64_t generated = 0;
			std::uint8_t markers = 0;
			std::optional<engine::LoadedCells> cells;
			// Frames whose passes the profiler still waits for, oldest first.
			std::deque<AwaitedFrame> awaiting;
		};

		Recording g_recording;
		std::optional<Session> g_session;
		std::atomic_bool g_loadingOpened{ false };

		// A loading screen can open and close within one frame.
		void OnTrackedMenu(render::TrackedMenu a_menu, bool a_opening)
		{
			if (a_menu == render::TrackedMenu::kLoading && a_opening)
				g_loadingOpened.store(true, std::memory_order_relaxed);
		}

		std::uint32_t PassIndex(std::string_view a_name, bool a_d3d12)
		{
			auto& passes = g_recording.passes;
			const auto found = std::ranges::find(passes, a_name, &Pass::name);
			const auto index = static_cast<std::uint32_t>(found - passes.begin());
			if (found == passes.end())
				passes.emplace_back(std::string(a_name), a_d3d12);
			return index;
		}

		void AssignPasses(const Profiler::CollectedFrame& a_collected)
		{
			auto& awaiting = g_session->awaiting;
			const auto next = a_collected.index + 1;
			// Frames the profiler skipped are never collected.
			while (!awaiting.empty() && awaiting.front().next < next)
				awaiting.pop_front();
			if (awaiting.empty() || awaiting.front().next != next)
				return;
			auto& frame = g_recording.frames[awaiting.front().index];
			awaiting.pop_front();
			frame.timed = !a_collected.passes.empty();
			for (const auto& [name, time] : a_collected.passes)
				frame.passes.emplace_back(PassIndex(name, false), time.gpuMs, time.cpuMs);
			for (const auto& sample : a_collected.external)
				frame.passes.emplace_back(PassIndex(sample.name, true), sample.gpuMs, 0.0f);
		}

		void CloseFrame(Session& a_session)
		{
			if (a_session.stopping)
				return;
			const auto& profiler = profiling::GetProfiler();
			const auto generation = render::TemporalPipeline::Get().GetFrameGenerationDiagnostics(false);
			a_session.awaiting.emplace_back(profiler.GetFrameIndex(), g_recording.frames.size());
			g_recording.frames.push_back({ .sequence = a_session.sequence,
				.ms = profiler.GetFrameStats().lastMs,
				.generated = static_cast<std::uint32_t>(generation.generatedFrames - std::exchange(a_session.generated, generation.generatedFrames)),
				.markers = std::exchange(a_session.markers, std::uint8_t{ 0 }),
				.frameGeneration = generation.active });
			g_recording.full = g_recording.frames.size() >= a_session.limit;
			a_session.stopping = g_recording.full;
		}

		// Reposts itself each frame, so nothing runs between recordings.
		void Step()
		{
			auto& session = *g_session;
			profiling::KeepActive(kDrainSteps);
			if (g_loadingOpened.exchange(false, std::memory_order_relaxed) || render::GetFrameState().mainOrLoading)
				session.markers |= kLoadingScreen;
			if (engine::IsShaderCompileBatchActive())
				session.markers |= kShaderCompile;
			if (const auto cells = engine::GetLoadedCells(); cells != std::exchange(session.cells, cells))
				session.markers |= kCellsMoved;
			// Frames without a world, such as a loading screen, join the next one.
			if (const auto sequence = profiling::FrameSequence(); sequence != std::exchange(session.sequence, sequence))
				CloseFrame(session);
			const bool finished = session.stopping && (session.awaiting.empty() || ++session.drainSteps >= kDrainSteps);
			if (finished || !render::GetFrameDispatcher().Post(&Step)) {
				profiling::GetProfiler().SetFrameCallback({});
				g_recording.recording = false;
				g_session.reset();
			}
		}
	}

	void Start(std::size_t a_frames)
	{
		g_recording = { .id = g_recording.id + 1, .recording = true };
		g_recording.frames.reserve(a_frames);
		auto& session = g_session.emplace();
		session.limit = a_frames;
		session.sequence = profiling::FrameSequence();
		session.generated = render::TemporalPipeline::Get().GetFrameGenerationDiagnostics(false).generatedFrames;
		session.cells = engine::GetLoadedCells();
		render::AddMenuListener(&OnTrackedMenu);
		g_loadingOpened.store(false, std::memory_order_relaxed);
		profiling::GetProfiler().SetFrameCallback(&AssignPasses);
		Step();
	}

	void Stop() noexcept
	{
		if (g_session)
			g_session->stopping = true;
	}

	void Clear() noexcept
	{
		g_recording = { .id = g_recording.id };
	}

	const Recording& Get() noexcept
	{
		return g_recording;
	}
}
