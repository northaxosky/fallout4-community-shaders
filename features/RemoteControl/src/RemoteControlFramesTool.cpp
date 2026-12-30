#include "RemoteControlTools.h"

#include "FrameRecorder.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <ranges>

namespace cs::features::remote_control
{
	namespace
	{
		using namespace frame_recorder;

		constexpr std::size_t kDefaultFrames = 3600;
		constexpr std::size_t kWorstPasses = 8;

		double Rounded(float a_ms) { return std::round(static_cast<double>(a_ms) * 1e4) / 1e4; }

		Json Status()
		{
			const auto& recording = Get();
			return { { "id", recording.id }, { "recording", recording.recording }, { "frames", recording.frames.size() }, { "full", recording.full } };
		}

		// D3D11 passes only: D3D12 ones run beside them on their own queue.
		float PassTotal(const Frame& a_frame, float PassTime::* a_time)
		{
			return std::accumulate(a_frame.passes.begin(), a_frame.passes.end(), 0.0f, [&](float a_sum, const PassTime& a_pass) {
				return Get().passes[a_pass.pass].d3d12 ? a_sum : a_sum + a_pass.*a_time;
			});
		}

		Json Markers(const Frame& a_frame)
		{
			auto markers = Json::array();
			for (const auto& [bit, name] : { std::pair{ kShaderCompile, "shaderCompile" }, { kLoadingScreen, "loadingScreen" }, { kCellsMoved, "cellsMoved" } }) {
				if (a_frame.markers & bit)
					markers.push_back(name);
			}
			return markers;
		}

		Json WorstFrame(std::size_t a_index)
		{
			const auto& frame = Get().frames[a_index];
			auto times = frame.passes;
			const auto cost = [](const PassTime& a_pass) { return std::max(a_pass.gpuMs, a_pass.cpuMs); };
			std::ranges::sort(times, std::greater{}, cost);
			auto passes = Json::array();
			for (const auto& pass : times | std::views::take(kWorstPasses))
				passes.push_back({ { "name", Get().passes[pass.pass].name }, { "gpuMs", Rounded(pass.gpuMs) }, { "cpuMs", Rounded(pass.cpuMs) } });
			return { { "index", a_index }, { "sequence", frame.sequence }, { "frameMs", Rounded(frame.ms) },
				{ "gpuMs", frame.timed ? Json(Rounded(PassTotal(frame, &PassTime::gpuMs))) : Json() },
				{ "cpuMs", frame.timed ? Json(Rounded(PassTotal(frame, &PassTime::cpuMs))) : Json() },
				{ "generated", frame.generated }, { "markers", Markers(frame) }, { "passes", std::move(passes) } };
		}

		template <class Value>
		Json Column(Value&& a_value)
		{
			auto column = Json::array();
			for (const auto& frame : Get().frames)
				column.push_back(a_value(frame));
			return column;
		}

		Json Columns()
		{
			const auto total = [](float PassTime::* a_time) {
				return Column([a_time](const Frame& a_frame) { return a_frame.timed ? Json(Rounded(PassTotal(a_frame, a_time))) : Json(); });
			};
			auto passes = Json::object();
			for (std::uint32_t index = 0; index < Get().passes.size(); ++index) {
				const auto pass = [index](float PassTime::* a_time) {
					return Column([index, a_time](const Frame& a_frame) {
						const auto found = std::ranges::find(a_frame.passes, index, &PassTime::pass);
						return found == a_frame.passes.end() ? Json() : Json(Rounded((*found).*a_time));
					});
				};
				passes[Get().passes[index].name] = { { "gpuMs", pass(&PassTime::gpuMs) }, { "cpuMs", pass(&PassTime::cpuMs) } };
			}
			return { { "sequence", Column([](const Frame& a_frame) { return a_frame.sequence; }) },
				{ "frameMs", Column([](const Frame& a_frame) { return Rounded(a_frame.ms); }) },
				{ "gpuMs", total(&PassTime::gpuMs) },
				{ "cpuMs", total(&PassTime::cpuMs) },
				{ "generated", Column([](const Frame& a_frame) { return a_frame.generated; }) },
				{ "frameGeneration", Column([](const Frame& a_frame) { return a_frame.frameGeneration; }) },
				{ "markers", Column(&Markers) },
				{ "passes", std::move(passes) } };
		}

		Json Read(std::size_t a_worst, bool a_columns)
		{
			const auto& frames = Get().frames;
			auto result = Status();
			if (frames.empty())
				return result;
			std::vector<std::size_t> order(frames.size());
			std::iota(order.begin(), order.end(), std::size_t{ 0 });
			std::ranges::sort(order, std::greater{}, [&](std::size_t a_index) { return frames[a_index].ms; });
			const auto slowest = [&](double a_share) { return Rounded(frames[order[static_cast<std::size_t>(a_share * static_cast<double>(order.size() - 1))]].ms); };
			const auto sum = std::accumulate(frames.begin(), frames.end(), 0.0, [](double a_sum, const Frame& a_frame) { return a_sum + a_frame.ms; });
			result["generated"] = std::accumulate(frames.begin(), frames.end(), 0u, [](auto a_sum, const Frame& a_frame) { return a_sum + a_frame.generated; });
			result["frameMs"] = { { "avg", Rounded(static_cast<float>(sum / static_cast<double>(frames.size()))) }, { "median", slowest(0.5) }, { "p95", slowest(0.05) }, { "p99", slowest(0.01) }, { "max", slowest(0.0) } };
			auto& worst = result["worst"] = Json::array();
			for (const auto index : order | std::views::take(a_worst))
				worst.push_back(WorstFrame(index));
			if (a_columns)
				result["columns"] = Columns();
			return result;
		}

		Json Apply(const std::string& a_action, std::size_t a_frames, std::size_t a_worst, bool a_columns)
		{
			if (a_action == "stop")
				Stop();
			else if (a_action != "status" && Get().recording)
				return Error("a recording is running; stop it and poll status first", Status());
			if (a_action == "read")
				return Read(a_worst, a_columns);
			if (a_action == "start")
				Start(a_frames);
			if (a_action == "clear")
				Clear();
			return Status();
		}

		Json Handle(const Json& a_args)
		{
			const auto action = a_args.value("action", std::string{});
			if (action != "start" && action != "stop" && action != "status" && action != "read" && action != "clear")
				return Error("unknown action (start|stop|status|read|clear)", { { "action", action } });
			const auto frames = std::clamp<std::size_t>(a_args.value("frames", kDefaultFrames), 1, kMaxFrames);
			const auto worst = std::min<std::size_t>(a_args.value("worst", std::size_t{ 10 }), kMaxFrames);
			return OnFrame([action, frames, worst, columns = a_args.value("columns", false)] { return Apply(action, frames, worst, columns); });
		}
	}

	const Tool kFramesTool{
		"communityshaders.frames",
		R"({"description":"Record every frame's time, passes and events, to find the frames that stutter. Idle until started. Action-dispatched. start: frames (1-16384, default 3600); records from the next frame until stop or the limit (full). stop: ends it a few frames later, once the GPU returned the last pass times; poll status until recording is false. status -> {id,recording,frames,full}. read: worst (default 10), columns (boolean, default false) -> status plus {generated,frameMs:{avg,median,p95,p99,max},worst:[{index,sequence,frameMs,gpuMs,cpuMs,generated,markers,passes:[{name,gpuMs,cpuMs}]}]}, slowest frame first with its eight costliest passes; columns adds {columns:{sequence,frameMs,gpuMs,cpuMs,generated,frameGeneration,markers,passes:{name:{gpuMs,cpuMs}}}}, equal-length arrays with one entry per frame, null where nothing was timed (large: write it to a file). clear: frees the recorded frames, as the next start does. Each entry is one real frame, measured from one deferred composite to the next; generated counts the frames Frame Generation reported during it and is never mixed into the times. gpuMs and cpuMs add up the profiler's D3D11 passes, not the whole frame. Passes named D3D12:: sit in the frame their result arrived in, a few frames after they ran. markers: shaderCompile (a runtime compile batch was active), loadingScreen (main menu or loading screen, whose whole length joins the next frame), cellsMoved (the loaded exterior cells changed).","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["start","stop","status","read","clear"]},"frames":{"type":"integer","minimum":1,"maximum":16384},"worst":{"type":"integer","minimum":0},"columns":{"type":"boolean"}},"required":["action"]}})",
		&Handle
	};
}
