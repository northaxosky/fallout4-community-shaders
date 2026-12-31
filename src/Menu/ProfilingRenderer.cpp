#include "ProfilingRenderer.h"

#include "Render/FrameProfiler.h"
#include "Utils/PerfUtils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <unordered_map>

namespace cs
{
	namespace
	{
		std::uint32_t HslToRgba(float h, float s, float l)
		{
			auto hue2rgb = [](float p, float q, float t) -> float {
				if (t < 0.0f)
					t += 1.0f;
				if (t > 1.0f)
					t -= 1.0f;
				if (t < 1.0f / 6.0f)
					return p + (q - p) * 6.0f * t;
				if (t < 0.5f)
					return q;
				if (t < 2.0f / 3.0f)
					return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
				return p;
			};

			float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
			float p = 2.0f * l - q;
			float r = hue2rgb(p, q, h + 1.0f / 3.0f);
			float g = hue2rgb(p, q, h);
			float b = hue2rgb(p, q, h - 1.0f / 3.0f);

			return ui::Pack({ r, g, b });
		}

		constexpr float kGoldenRatio = 0.618033988749895f;
		constexpr float kGraphHeadroomScale = 1.2f;
		// Sizes in units of body text height.
		constexpr float kMainGraphLegendUnits = 12.4f;
		constexpr float kFeatureGraphLegendUnits = 9.5f;
		constexpr float kMainGraphHeightUnits = 8.6f;
		constexpr float kFeatureGraphHeightUnits = 4.8f;
		constexpr float kMainGraphMinFrameTimeSec = 0.0001f;
		constexpr float kFeatureGraphMinFrameTimeSec = 0.00001f;
		// Timings sort slowest first on the first click, names A to Z.
		constexpr std::array kTimingColumns{
			ui::Column{ .label = "Pass" },
			ui::Column{ .label = "Avg", .cell = ui::Units(3.0f), .descending = true },
			ui::Column{ .label = "P95", .cell = ui::Units(3.0f), .descending = true },
			ui::Column{ .label = "P99", .cell = ui::Units(3.0f), .descending = true },
			ui::Column{ .label = "%", .cell = ui::Units(2.6f), .descending = true }
		};
		constexpr double kStatsRefreshSeconds = 1.0;
		constexpr float kFeatureCostGoodMs = 1.0f;
		constexpr float kFeatureCostWarningMs = 3.0f;

		// % is the average's share, so it sorts like Avg.
		template <class Row, class NameOf, class MetricsOf>
		std::vector<Util::TableRowSortFunc<const Row*>> TimingRowSorts(NameOf a_nameOf, MetricsOf a_metricsOf)
		{
			auto byName = [a_nameOf](const Row* a_lhs, const Row* a_rhs, bool a_ascending) {
				auto less = [](const std::string& a_l, const std::string& a_r) {
					return std::ranges::lexicographical_compare(a_l, a_r, [](char a_x, char a_y) {
						return std::tolower(static_cast<unsigned char>(a_x)) < std::tolower(static_cast<unsigned char>(a_y));
					});
				};
				return a_ascending ? less(a_nameOf(*a_lhs), a_nameOf(*a_rhs)) : less(a_nameOf(*a_rhs), a_nameOf(*a_lhs));
			};
			auto byMetric = [a_metricsOf](size_t a_index) {
				return [a_metricsOf, a_index](const Row* a_lhs, const Row* a_rhs, bool a_ascending) {
					const float l = a_metricsOf(*a_lhs)[a_index];
					const float r = a_metricsOf(*a_rhs)[a_index];
					return a_ascending ? l < r : r < l;
				};
			};
			return { byName, byMetric(0), byMetric(1), byMetric(2), byMetric(0) };
		}

		bool IsHidden(std::span<const std::string> a_hidden, const std::string& a_group)
		{
			return std::ranges::find(a_hidden, a_group) != a_hidden.end();
		}

		bool GroupNode(const std::string& a_name, std::unordered_set<std::string>& a_expanded)
		{
			const bool open = a_expanded.contains(a_name);
			if (!ui::Selectable(std::format("{} {}##{}", open ? "v" : ">", a_name, a_name)))
				return open;
			if (open)
				a_expanded.erase(a_name);
			else
				a_expanded.insert(a_name);
			return !open;
		}

		void IndentedText(const std::string& a_text)
		{
			const ui::Layout indent{ "indent", { ui::Units(0.7f), ui::Fill() } };
			indent.Next();
			indent.Next();
			ui::Text(a_text);
		}
	}

	std::uint32_t ProfilingRenderer::GetGroupColor(const std::string& groupName)
	{
		auto it = groupColorMap.find(groupName);
		if (it != groupColorMap.end())
			return it->second;

		float hue = std::fmod(nextColorIndex * kGoldenRatio, 1.0f);
		const auto color = HslToRgba(hue, 0.7f, 0.55f);
		groupColorMap[groupName] = color;
		nextColorIndex++;
		return color;
	}

	std::uint32_t ProfilingRenderer::HeatColor(float value, float maxValue)
	{
		if (maxValue <= 0.0f)
			return 0;

		float x = std::clamp(value / maxValue, 0.0f, 1.0f);

		float x2 = x * x;
		float x3 = x2 * x;
		float x4 = x2 * x2;
		float x5 = x3 * x2;

		float r = 0.13572138f + 4.61539260f * x - 42.66032258f * x2 + 132.13108234f * x3 - 152.94239396f * x4 + 59.28637943f * x5;
		float g = 0.09140261f + 2.19418839f * x + 4.84296658f * x2 - 14.18503333f * x3 + 4.27729857f * x4 + 2.82956604f * x5;
		float b = 0.10667330f + 12.64194608f * x - 60.58204836f * x2 + 110.36276771f * x3 - 89.90310912f * x4 + 27.34824973f * x5;

		return ui::Pack({ r, g, b, static_cast<float>(ui::Theme().windowBackground & 0xFFu) / 255.0f });
	}

	void ProfilingRenderer::HeatCell(const ui::Table& table, std::string_view text, float value, float maxValue)
	{
		table.Next({ .background = HeatColor(value, maxValue) });
		ui::Text(text, { .align = ui::TextAlign::kEnd });
	}

	void ProfilingRenderer::MillisecondsCell(const ui::Table& table, float value, float maxValue)
	{
		HeatCell(table, std::format("{:.3f}", value), value, maxValue);
	}

	void ProfilingRenderer::RenderTimingModeToggle()
	{
		static constexpr std::array kModes{
			ui::ChoiceOption<TimingMode>{ TimingMode::GPU, "GPU" },
			ui::ChoiceOption<TimingMode>{ TimingMode::CPU, "CPU" }
		};
		if (ui::Choice("ProfilingTimingMode", timingMode, kModes, { .style = ui::ChoiceStyle::kButtons }))
			timeSinceLastUpdate = kStatsRefreshSeconds;
	}

	std::vector<std::string> ProfilingRenderer::CurrentGroups()
	{
		render::profiling::KeepActive();
		std::vector<std::string> groups;
		for (const auto& result : render::profiling::GetProfiler().GetResults()) {
			if (result.valid)
				groups.emplace_back(render::profiling::GroupOf(result.name));
		}
		std::ranges::sort(groups);
		groups.erase(std::ranges::unique(groups).begin(), groups.end());
		return groups;
	}

	void ProfilingRenderer::RenderGraph(GraphState& a_graph, std::span<const std::string> a_hiddenGroups)
	{
		render::profiling::KeepActive();
		auto& profiler = render::profiling::GetProfiler();
		const auto& results = profiler.GetResults();
		bool cpuMode = (timingMode == TimingMode::CPU);

		if (results.empty())
			return;

		std::vector<legit::ProfilerTask> tasks;

		double accumulated = 0.0;
		for (const auto& result : results) {
			if (!result.valid || result.external)
				continue;

			float timeMs = cpuMode ? result.cpuTimeMs : result.gpuTimeMs;

			const std::string groupName(render::profiling::GroupOf(result.name));
			if (IsHidden(a_hiddenGroups, groupName))
				continue;

			legit::ProfilerTask task;
			task.startTime = accumulated / 1000.0;
			task.endTime = (accumulated + timeMs) / 1000.0;
			task.name = result.name;
			task.color = GetGroupColor(groupName);
			tasks.push_back(task);
			accumulated += timeMs;
		}

		if (!tasks.empty())
			a_graph.Render(tasks, kMainGraphLegendUnits, kMainGraphHeightUnits, kMainGraphMinFrameTimeSec);
	}

	void ProfilingRenderer::GraphState::Render(const std::vector<legit::ProfilerTask>& tasks, float legendUnits, float heightUnits, float minFrameTimeSec)
	{
		if (gate.ShouldSample())
			graph.LoadFrameData(tasks.data(), tasks.size());

		const float maxFrameTimeSec = std::max(graph.GetPeakFrameTime() * kGraphHeadroomScale, minFrameTimeSec);
		graph.RenderTimings(legendUnits, heightUnits, 0, maxFrameTimeSec, Util::GetUIScale());
	}

	void ProfilingRenderer::RenderStatistics(Surface a_surface, std::span<const std::string> a_hiddenGroups)
	{
		const bool showTable = a_surface == Surface::kPage;
		render::profiling::KeepActive();
		auto& profiler = render::profiling::GetProfiler();

		bool cpuMode = (timingMode == TimingMode::CPU);
		if (showTable) {
			RenderTimingModeToggle();
			cpuMode = (timingMode == TimingMode::CPU);
			ui::Separator();
		}

		const double currentTime = Util::GetNowSecs();
		const double deltaTime = currentTime - lastFrameTime;
		lastFrameTime = currentTime;
		timeSinceLastUpdate += deltaTime;

		if (timeSinceLastUpdate >= kStatsRefreshSeconds) {
			timeSinceLastUpdate = 0.0;

			cachedGroups.clear();
			cachedTotalAvgMs = 0.0f;
			cachedTotalP95Ms = 0.0f;
			cachedTotalP99Ms = 0.0f;
			cachedMax = {};
			cachedExternalMax = {};
			std::unordered_map<std::string, size_t> groupIndex;

			for (const auto& result : profiler.GetStatistics()) {
				if (!result.valid)
					continue;

				float avg = cpuMode ? result.cpuAvgMs : result.avgMs;
				float p95 = cpuMode ? result.cpuP95Ms : result.p95Ms;
				float p99 = cpuMode ? result.cpuP99Ms : result.p99Ms;

				if (!result.external) {
					cachedTotalAvgMs += avg;
					cachedTotalP95Ms += p95;
					cachedTotalP99Ms += p99;
				}

				auto pos = result.name.find("::");
				if (pos != std::string::npos) {
					std::string groupName = result.name.substr(0, pos);
					std::string passLabel = result.name.substr(pos + 2);

					auto it = groupIndex.find(groupName);
					if (it == groupIndex.end()) {
						groupIndex[groupName] = cachedGroups.size();
						cachedGroups.push_back({ groupName, 0, 0, 0 });
					}

					auto& group = cachedGroups[groupIndex[groupName]];
					if (!result.external) {
						group.totalAvgMs += avg;
						group.totalP95Ms += p95;
						group.totalP99Ms += p99;
					}
					group.passes.push_back({ passLabel, avg, p95, p99, result.external });
				} else {
					groupIndex[result.name] = cachedGroups.size();
					cachedGroups.push_back({ result.name, avg, p95, p99 });
				}
			}

			for (auto& group : cachedGroups) {
				group.external = !group.passes.empty() && std::ranges::all_of(group.passes, &PassEntry::external);
				for (const auto& pass : group.passes) {
					if (!pass.external)
						continue;
					cachedExternalMax.Include(pass.avgMs, pass.p95Ms, pass.p99Ms);
					// A child's time is already inside its parent's row.
					const auto slash = pass.label.rfind('/');
					if (slash != std::string::npos &&
						std::ranges::any_of(group.passes, [&](const PassEntry& a_parent) { return a_parent.label == pass.label.substr(0, slash); }))
						continue;
					if (group.external) {
						group.totalAvgMs += pass.avgMs;
						group.totalP95Ms += pass.p95Ms;
						group.totalP99Ms += pass.p99Ms;
					}
				}
				if (group.external) {
					cachedExternalMax.Include(group.totalAvgMs, group.totalP95Ms, group.totalP99Ms);
					continue;
				}
				cachedMax.Include(group.totalAvgMs, group.totalP95Ms, group.totalP99Ms);
			}
		}

		if (cachedGroups.empty()) {
			ui::Text("No timing data available (enter game world)", { .tone = ui::Tone::kDisabled });
			return;
		}

		RenderGraph(showTable ? gpuGraph : overlayGraph, a_hiddenGroups);

		if (!showTable)
			return;
		const ui::Table table{ "Profiler", { .sortable = true, .sortClearable = true, .columns = kTimingColumns } };
		if (!table)
			return;

		// Passes sort inside their group; unsorted keeps the order they ran in.
		const auto groupSorts = TimingRowSorts<GroupEntry>([](const GroupEntry& a_group) -> const std::string& { return a_group.name; },
			[](const GroupEntry& a_group) { return std::array{ a_group.totalAvgMs, a_group.totalP95Ms, a_group.totalP99Ms }; });
		const auto passSorts = TimingRowSorts<PassEntry>([](const PassEntry& a_pass) -> const std::string& { return a_pass.label; },
			[](const PassEntry& a_pass) { return std::array{ a_pass.avgMs, a_pass.p95Ms, a_pass.p99Ms }; });
		std::vector<const GroupEntry*> groups;
		groups.reserve(cachedGroups.size());
		for (const auto& group : cachedGroups)
			groups.push_back(&group);
		Util::SortTableRows(groups, table, groupSorts);

		const auto metrics = [&](float a_avg, float a_p95, float a_p99, bool a_external) {
			const auto& max = a_external ? cachedExternalMax : cachedMax;
			MillisecondsCell(table, a_avg, max.avgMs);
			MillisecondsCell(table, a_p95, max.p95Ms);
			MillisecondsCell(table, a_p99, max.p99Ms);
			if (a_external || cachedTotalAvgMs <= 0.0f) {
				table.Next();
				return;
			}
			const float percent = a_avg / cachedTotalAvgMs * 100.0f;
			HeatCell(table, std::format("{:.1f}", percent), percent, 100.0f);
		};

		for (const GroupEntry* group : groups) {
			table.Next();
			bool open = false;
			if (group->passes.empty())
				ui::Text(group->name);
			else
				open = GroupNode(group->name, expandedGroups);
			metrics(group->totalAvgMs, group->totalP95Ms, group->totalP99Ms, group->external);
			if (!open)
				continue;
			std::vector<const PassEntry*> passes;
			passes.reserve(group->passes.size());
			for (const auto& pass : group->passes)
				passes.push_back(&pass);
			Util::SortTableRows(passes, table, passSorts);
			for (const PassEntry* pass : passes) {
				table.Next();
				IndentedText(pass->label);
				metrics(pass->avgMs, pass->p95Ms, pass->p99Ms, pass->external);
			}
		}
	}

	ProfilingRenderer::FeatureTimings ProfilingRenderer::CollectFeatureTimings(const std::string& featurePrefix)
	{
		render::profiling::KeepActive();
		auto& profiler = render::profiling::GetProfiler();
		const bool cpuMode = (timingMode == TimingMode::CPU);
		const auto prefix = GetFeatureTimerPrefix(featurePrefix);
		auto& state = featureGraphs[featurePrefix];
		const double currentTime = Util::GetNowSecs();
		if (state.lastStatisticsUpdate < 0.0 || currentTime - state.lastStatisticsUpdate >= kStatsRefreshSeconds) {
			state.statistics.clear();
			for (const auto& result : profiler.GetStatistics(prefix))
				state.statistics.insert_or_assign(result.name, PassStatistics{ result.avgMs, result.p95Ms, result.p99Ms, result.cpuAvgMs, result.cpuP95Ms, result.cpuP99Ms });
			state.lastStatisticsUpdate = currentTime;
		}
		FeatureTimings timings;
		for (const auto& r : profiler.GetResults()) {
			if (!IsFeatureTimerResult(r, prefix))
				continue;
			const float timeMs = cpuMode ? r.cpuTimeMs : r.gpuTimeMs;
			// Show a new pass's current sample until the next statistics refresh.
			float avg = timeMs;
			float p95 = timeMs;
			float p99 = timeMs;
			if (const auto cached = state.statistics.find(r.name); cached != state.statistics.end()) {
				const auto& statistics = cached->second;
				avg = cpuMode ? statistics.cpuAvgMs : statistics.avgMs;
				p95 = cpuMode ? statistics.cpuP95Ms : statistics.p95Ms;
				p99 = cpuMode ? statistics.cpuP99Ms : statistics.p99Ms;
			}
			timings.entries.push_back({ r.name.substr(prefix.size()), timeMs, avg, p95, p99, r.external });
			if (!r.external) {
				timings.totalAvgMs += avg;
				timings.totalP95Ms += p95;
				timings.totalP99Ms += p99;
			}
			timings.max.Include(avg, p95, p99);
		}
		return timings;
	}

	bool ProfilingRenderer::HasFeatureCost(const std::string& featurePrefix)
	{
		return std::ranges::any_of(CollectFeatureTimings(featurePrefix).entries, [](const auto& a_entry) { return !a_entry.external; });
	}

	void ProfilingRenderer::RenderFeatureCost(const std::string& featurePrefix)
	{
		const auto timings = CollectFeatureTimings(featurePrefix);
		const float cost = timings.totalAvgMs;
		const auto tone = cost < kFeatureCostGoodMs ? ui::Tone::kSuccess : cost < kFeatureCostWarningMs ? ui::Tone::kWarning :
		                                                                                                  ui::Tone::kError;
		ui::Text(std::format("{} {:.{}f} ms", timingMode == TimingMode::CPU ? "CPU" : "GPU", cost, cost < 0.1f ? 3 : 2), { .tone = tone });
		if (const ui::Tooltip tooltip{}; tooltip) {
			ui::Text("Average time of this feature's own passes per frame.\nWork inside the game's shaders isn't counted.", { .tone = ui::Tone::kMuted });
			for (const auto& e : timings.entries)
				ui::Text(std::format("{:.3f} ms  {}", e.avgMs, e.label));
		}
	}

	void ProfilingRenderer::RenderFeatureTimers(const std::string& featurePrefix)
	{
		RenderTimingModeToggle();

		const auto timings = CollectFeatureTimings(featurePrefix);
		const auto& entries = timings.entries;
		if (entries.empty()) {
			ui::Text("No timing data", { .tone = ui::Tone::kDisabled });
			return;
		}

		std::vector<legit::ProfilerTask> tasks;
		double accumulated = 0.0;
		for (const auto& e : entries) {
			if (e.external)
				continue;
			legit::ProfilerTask task;
			task.startTime = accumulated / 1000.0;
			task.endTime = (accumulated + e.timeMs) / 1000.0;
			task.name = e.label;
			task.color = GetGroupColor(featurePrefix + "::" + e.label);
			tasks.push_back(task);
			accumulated += e.timeMs;
		}

		featureGraphs[featurePrefix].Render(tasks, kFeatureGraphLegendUnits, kFeatureGraphHeightUnits, kFeatureGraphMinFrameTimeSec);

		const ui::Table table{ "FeatureTimers", { .sortable = true, .sortClearable = true, .columns = std::span{ kTimingColumns }.first<4>() } };
		if (!table)
			return;

		// The Total row stays last whatever the order.
		std::vector<const FeatureTimerEntry*> rows;
		rows.reserve(entries.size());
		for (const auto& e : entries)
			rows.push_back(&e);
		Util::SortTableRows(rows, table,
			TimingRowSorts<FeatureTimerEntry>([](const FeatureTimerEntry& a_entry) -> const std::string& { return a_entry.label; },
				[](const FeatureTimerEntry& a_entry) { return std::array{ a_entry.avgMs, a_entry.p95Ms, a_entry.p99Ms }; }));

		for (const FeatureTimerEntry* row : rows) {
			table.Next();
			ui::Text(row->label);
			MillisecondsCell(table, row->avgMs, timings.max.avgMs);
			MillisecondsCell(table, row->p95Ms, timings.max.p95Ms);
			MillisecondsCell(table, row->p99Ms, timings.max.p99Ms);
		}

		table.Next();
		ui::Text("Total", { .tone = ui::Tone::kInfo });
		for (const float total : { timings.totalAvgMs, timings.totalP95Ms, timings.totalP99Ms }) {
			table.Next();
			ui::Text(std::format("{:.3f}", total), { .tone = ui::Tone::kInfo, .align = ui::TextAlign::kEnd });
		}
	}

	bool ProfilingRenderer::HasFeatureTimers(const std::string& featurePrefix)
	{
		render::profiling::KeepActive();
		const auto prefix = GetFeatureTimerPrefix(featurePrefix);
		const auto& results = render::profiling::GetProfiler().GetResults();

		return std::ranges::any_of(results, [&prefix](const auto& result) {
			return IsFeatureTimerResult(result, prefix);
		});
	}

	std::string ProfilingRenderer::GetFeatureTimerPrefix(const std::string& featurePrefix)
	{
		return featurePrefix + "::";
	}

	bool ProfilingRenderer::IsFeatureTimerResult(const Profiler::TimerResult& result, std::string_view prefix)
	{
		return result.valid && result.name.starts_with(prefix);
	}
}
