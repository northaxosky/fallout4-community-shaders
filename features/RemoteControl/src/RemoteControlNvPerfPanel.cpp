#include "RemoteControl.h"
#include "RemoteControlTools.h"

#include "Features/RemoteControl/NvPerf.h"
#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "Utils/PathUtf8.h"
#include "Utils/UI.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <memory>
#include <sstream>

namespace cs::features::remote_control
{
	namespace
	{
		constexpr std::size_t kMaxRecentCaptures = 8;

		struct RecentCapture
		{
			std::shared_ptr<const NvPerf::CaptureResult> result;
			std::chrono::steady_clock::time_point time;
		};

		// UI state only: nothing here is saved.
		struct Panel
		{
			std::vector<char> defaultMetricEnabled;  // per NvPerf::DefaultMetrics() entry
			dmui::TextInputValue extraMetrics;       // comma-separated name[:kind]
			dmui::TextInputValue ranges;             // comma-separated range filters
			int samples = 1;
			int delayFrames = 0;
			int nestingLevels = 1;
			std::string requestError;
			std::deque<RecentCapture> recent;  // newest first
			std::uint64_t viewed = 0;
		};

		Panel g_panel;

		std::vector<std::string> SplitList(const std::string& a_text)
		{
			std::vector<std::string> parts;
			std::stringstream stream(a_text);
			for (std::string part; std::getline(stream, part, ',');) {
				const auto first = part.find_first_not_of(" \t");
				if (first == std::string::npos)
					continue;
				parts.push_back(part.substr(first, part.find_last_not_of(" \t") - first + 1));
			}
			return parts;
		}

		bool IsTimeMetric(const NvPerf::MetricRequest& a_metric)
		{
			return a_metric.name == "gpu__time_duration";
		}

		void Draw(std::string_view a_text, ui::Tone a_tone)
		{
			ui::Text(a_text, { .tone = a_tone, .wrap = true });
		}

		void RequestCapture(const std::vector<NvPerf::MetricRequest>& a_defaults)
		{
			auto& panel = g_panel;
			NvPerf::CaptureConfiguration configuration;
			for (std::size_t i = 0; i < a_defaults.size(); ++i) {
				if (panel.defaultMetricEnabled[i])
					configuration.metrics.push_back(a_defaults[i]);
			}
			panel.requestError.clear();
			for (const auto& text : SplitList(panel.extraMetrics.Text())) {
				NvPerf::MetricRequest metric;
				if (!NvPerf::ParseMetric(text, metric, panel.requestError))
					return;
				configuration.metrics.push_back(std::move(metric));
			}
			if (configuration.metrics.empty()) {
				panel.requestError = "Select at least one metric.";
				return;
			}
			configuration.ranges = SplitList(panel.ranges.Text());
			configuration.samples = static_cast<std::uint32_t>(panel.samples);
			configuration.delayFrames = static_cast<std::uint32_t>(panel.delayFrames);
			configuration.nestingLevels = static_cast<std::uint16_t>(panel.nestingLevels);
			std::uint64_t id = 0;
			NvPerf::RequestCapture(configuration, id, panel.requestError);
		}

		void DrawStatus(const NvPerf::Status& a_status)
		{
			switch (a_status.state) {
			case NvPerf::CaptureState::Waiting:
				Draw(std::format("Capture {}: waiting to start", a_status.captureId), ui::Tone::kInfo);
				break;
			case NvPerf::CaptureState::Capturing:
				Draw(std::format("Capture {}: sample {}/{}, pass {}/{}", a_status.captureId, a_status.sample + 1, a_status.samples,
						 a_status.pass + 1, a_status.passes),
					ui::Tone::kInfo);
				break;
			case NvPerf::CaptureState::Decoding:
				Draw(std::format("Capture {}: sample {}/{}, decoding", a_status.captureId, a_status.sample + 1, a_status.samples),
					ui::Tone::kInfo);
				break;
			default:
				break;
			}
		}

		// A table holds eight columns, so more metrics continue in further tables.
		void DrawSummary(const NvPerf::CaptureResult& a_result)
		{
			constexpr std::size_t kMetricsPerTable = DMUI_LAYOUT_MAX_CELLS - 2;
			constexpr std::size_t kVisibleRows = 18;
			constexpr float kScrollHeight = 28.0f;
			const auto& metrics = a_result.metrics;
			const auto& rows = a_result.summary;
			for (std::size_t first = 0; first == 0 || first < metrics.size(); first += kMetricsPerTable) {
				const auto last = (std::min)(first + kMetricsPerTable, metrics.size());
				std::vector<ui::Column> columns{ { "Range", ui::Fill(2.0f) }, { "Per frame", ui::Units(5.0f) } };
				for (auto m = first; m < last; ++m)
					columns.push_back({ IsTimeMetric(metrics[m]) ? "GPU time (ms)" : metrics[m].name.c_str() });
				const ui::Table table{ std::format("nvperf-summary-{}", first),
					{ .rowCount = rows.size(), .heightUnits = rows.size() > kVisibleRows ? kScrollHeight : 0.0f, .columns = columns } };
				if (!table)
					continue;
				for (const auto index : table.Rows()) {
					const auto& entry = rows[index];
					table.Next();
					ui::Text(entry.name);
					table.Next();
					ui::Text(std::format("{:.3g}", entry.occurrencesPerFrame), { .align = ui::TextAlign::kEnd });
					for (auto m = first; m < last; ++m) {
						table.Next();
						const double value = m < entry.values.size() ? entry.values[m] : std::nan("");
						if (std::isnan(value))
							ui::Text("-", { .tone = ui::Tone::kDisabled, .align = ui::TextAlign::kEnd });
						else
							ui::Text(std::format("{:.4g}", IsTimeMetric(metrics[m]) ? value / 1.0e6 : value), { .align = ui::TextAlign::kEnd });
					}
				}
			}
		}

		void DrawResult(const NvPerf::CaptureResult& a_result)
		{
			if (a_result.success)
				Draw(std::format("Capture {}: {} ranges, frames {}-{}, {} samples x {} passes", a_result.id, a_result.rangeResults.size(),
						 a_result.startFrame, a_result.endFrame, a_result.samples, a_result.passesPerSample),
					ui::Tone::kSuccess);
			else
				Draw(std::format("Capture {} failed: {}", a_result.id, a_result.error), ui::Tone::kError);
			for (const auto& metric : a_result.unsupportedMetrics)
				Draw(std::format("Unavailable on this GPU: {}", NvPerf::FormatMetric(metric)), ui::Tone::kWarning);

			if (!a_result.summary.empty())
				DrawSummary(a_result);
			const auto csv = util::PathToUtf8(a_result.csvPath);
			ui::Text(std::format("Every range of every sample: {}", csv), { .tone = ui::Tone::kDisabled, .wrap = true });
			if (const ui::Layout actions{ "nvperf-csv", { ui::Fit(), ui::Fit(), ui::Fit() } }; actions) {
				actions.Next();
				if (ui::Button({ .label = "Copy path" }))
					ui::SetClipboardText(csv);
				actions.Next();
				if (ui::Button({ .label = "Open CSV" }))
					Menu::OpenPath(a_result.csvPath, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE);
				actions.Next();
				if (ui::Button({ .label = "Show in folder" }))
					Menu::OpenPath(a_result.csvPath, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);
			}
		}

		// Lists the captures seen while the panel was open; returns the picked one.
		const NvPerf::CaptureResult* DrawRecentCaptures()
		{
			auto& recent = g_panel.recent;
			auto& viewed = g_panel.viewed;
			if (auto latest = NvPerf::LatestResult(); latest && (recent.empty() || recent.front().result->id != latest->id)) {
				viewed = latest->id;
				recent.push_front({ std::move(latest), std::chrono::steady_clock::now() });
				if (recent.size() > kMaxRecentCaptures)
					recent.pop_back();
			}
			const NvPerf::CaptureResult* picked = nullptr;
			for (const auto& [result, time] : recent) {
				const auto label = std::format("Capture {}, {}: {}", result->id, Util::TimeAgoString(time),
					result->success ? std::format("{} ranges, {} samples", result->summary.size(), result->samples) : result->error);
				if (ui::Selectable(std::format("{}###nvperf-{}", label, result->id), result->id == viewed))
					viewed = result->id;
				if (result->id == viewed)
					picked = result.get();
			}
			return picked;
		}
	}

	// Probe on first open; the capture itself runs on the render thread later.
	void DrawNvPerfPanel()
	{
		const ui::Section section{ "nvperf", { .title = "Nsight Perf (DX11)" } };
		if (!section)
			return;

		auto& panel = g_panel;
		ui::Text(
			"Measures NVIDIA GPU hardware counters (time, unit throughput, warp stalls) over the frame's perf events with the Nsight Perf SDK. "
			"Each frame is one profiler pass; a sample takes as many frames as its metrics need passes. "
			"Also drivable through the devbench tool communityshaders.nvperf.",
			{ .wrap = true });

		NvPerf::Probe();
		const auto device = NvPerf::GetDeviceInfo();
		if (!device.built) {
			Draw("This build was compiled without Nsight Perf. Configure with --nvperf_sdk=<SDK folder>.", ui::Tone::kWarning);
			return;
		}
		if (!device.gpuSupported) {
			Draw(std::format("Nsight Perf is unavailable: {}", device.error), ui::Tone::kWarning);
			ui::Text(std::format("Library: {}", util::PathToUtf8(device.libraryPath)), { .tone = ui::Tone::kDisabled, .wrap = true });
			return;
		}
		Draw(std::format("{} (chip {})", device.deviceName, device.chipName), ui::Tone::kSuccess);

		const auto defaults = NvPerf::DefaultMetrics();
		if (panel.defaultMetricEnabled.size() != defaults.size())
			panel.defaultMetricEnabled.assign(defaults.size(), 1);

		ui::DrawActionField({ "nvperf-ranges", { .label = "Ranges",
												   .help = "Comma-separated perf event names; a trailing * matches every name with that prefix. "
														   "Empty measures every outermost range. Engine passes (shadow maps, BSShaderAccumulator batches) "
														   "only exist when Frame Annotations was enabled at startup." } },
			[&] { ui::TextInput("value", panel.ranges); });

		if (const ui::Section metrics{ "nvperf-metrics", { .title = "Metrics", .count = static_cast<std::uint32_t>(defaults.size()), .collapsible = true, .collapsed = true } }; metrics) {
			for (std::size_t i = 0; i < defaults.size(); ++i) {
				bool enabled = panel.defaultMetricEnabled[i] != 0;
				const auto label = NvPerf::FormatMetric(defaults[i]);
				if (ui::Toggle(label, enabled, { .label = label }))
					panel.defaultMetricEnabled[i] = enabled ? 1 : 0;
			}
			ui::DrawActionField({ "nvperf-extra-metrics", { .label = "Extra metrics", .help = "Comma-separated name[:counter|ratio|throughput|active|elapsed|percycle]." } },
				[&] { ui::TextInput("value", panel.extraMetrics); });
		}

		ui::DrawActionField({ "nvperf-samples", { .label = "Samples" } },
			[&] { return ui::Numeric("value", panel.samples, { .min = 1, .max = 16 }); });
		ui::DrawActionField({ "nvperf-nesting", { .label = "Nesting levels", .help = "Selected ranges nested this deep are measured too. Each level multiplies the passes." } },
			[&] { return ui::Numeric("value", panel.nestingLevels, { .min = 1, .max = 4 }); });
		ui::DrawActionField({ "nvperf-delay", { .label = "Delay (frames)" } },
			[&] { return ui::Numeric("value", panel.delayFrames, { .min = 0, .max = 600 }); });

		const auto status = NvPerf::GetStatus();
		const bool busy = status.state == NvPerf::CaptureState::Waiting || status.state == NvPerf::CaptureState::Capturing ||
		                  status.state == NvPerf::CaptureState::Decoding;
		if (busy) {
			if (ui::DrawButtonField({ "nvperf-capture", { .label = "Capture" } }, "Cancel"))
				NvPerf::CancelCapture();
		} else if (ui::DrawButtonField({ "nvperf-capture", { .label = "Capture" } }, "Start")) {
			RequestCapture(defaults);
		}
		if (!panel.requestError.empty())
			Draw(panel.requestError, ui::Tone::kError);
		DrawStatus(status);

		if (const auto* result = DrawRecentCaptures())
			DrawResult(*result);
	}
}
