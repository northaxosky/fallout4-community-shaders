#include "ProfilingRenderer.h"

#include "Render/FrameProfiler.h"
#include "Utils/PerfUtils.h"

#include <DearModdingUI/UI/Colors.h>
#include <DearModdingUI/UI/DrawList.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <unordered_map>

namespace cs
{
	namespace
	{
		using dmui::ui::Color32;
		using dmui::ui::TableColumnFlags;
		using dmui::ui::Vec2;
		using dmui::ui::Vec4;

		// FO4: DmUI packs colors as RRGGBBAA rather than IM_COL32's ABGR.
		Color32 HslToColor32(float h, float s, float l)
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

			return dmui::ui::ColorConvertFloat4ToU32(Vec4{ r, g, b, 1.0f });
		}

		constexpr float kGoldenRatio = 0.618033988749895f;
		constexpr float kGraphHeadroomScale = 1.2f;
		constexpr float kMainGraphLegendWidth = 260.0f;
		constexpr float kFeatureGraphLegendWidth = 200.0f;
		constexpr float kMinGraphWidth = 100.0f;
		constexpr float kMainGraphHeight = 180.0f;
		constexpr float kFeatureGraphHeight = 100.0f;
		constexpr float kMainGraphMinFrameTimeSec = 0.0001f;
		constexpr float kFeatureGraphMinFrameTimeSec = 0.00001f;
		constexpr float kTimingTableMetricColumnWidth = 55.0f;
		constexpr float kTimingTablePercentColumnWidth = 45.0f;
		constexpr double kStatsRefreshSeconds = 1.0;
		constexpr float kFeatureCostGoodMs = 1.0f;
		constexpr float kFeatureCostWarningMs = 3.0f;

		Vec4 DefaultTextColor()
		{
			return dmui::ui::GetStyleColor(dmui::ui::Color::kText);
		}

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

		struct GraphLayout
		{
			float graphWidth;
			float legendWidth;
			float height;
			float uiScale;
		};

		GraphLayout GetGraphLayout(float availableWidth, float baseLegendWidth, float baseHeight)
		{
			const float uiScale = Util::GetUIScale();
			const float contentWidth = std::max(0.0f, availableWidth);
			const float minGraphWidth = kMinGraphWidth * uiScale;
			const float desiredLegendWidth = baseLegendWidth * uiScale;
			const float legendWidth = contentWidth > minGraphWidth ?
			                              std::min(desiredLegendWidth, contentWidth - minGraphWidth) :
			                              0.0f;

			return {
				contentWidth - legendWidth,
				legendWidth,
				baseHeight * uiScale,
				uiScale
			};
		}

		bool IsHidden(std::span<const std::string> a_hidden, const std::string& a_group)
		{
			return std::ranges::find(a_hidden, a_group) != a_hidden.end();
		}

		// FO4: DmUI has no TreeNodeEx; a selectable with an arrow toggles the group.
		bool GroupNode(const std::string& a_name, std::unordered_set<std::string>& a_expanded)
		{
			const bool open = a_expanded.contains(a_name);
			const auto label = std::string(open ? "v " : "> ") + a_name + "##group";
			if (dmui::ui::Selectable(label.c_str())) {
				if (open)
					a_expanded.erase(a_name);
				else
					a_expanded.insert(a_name);
				return !open;
			}
			return open;
		}
	}

	Color32 ProfilingRenderer::GetGroupColor(const std::string& groupName)
	{
		auto it = groupColorMap.find(groupName);
		if (it != groupColorMap.end())
			return it->second;

		float hue = std::fmod(nextColorIndex * kGoldenRatio, 1.0f);
		Color32 color = HslToColor32(hue, 0.7f, 0.55f);
		groupColorMap[groupName] = color;
		nextColorIndex++;
		return color;
	}

	Vec4 ProfilingRenderer::HeatColor(float value, float maxValue)
	{
		if (maxValue <= 0.0f)
			return DefaultTextColor();

		float x = std::clamp(value / maxValue, 0.0f, 1.0f);

		float x2 = x * x;
		float x3 = x2 * x;
		float x4 = x2 * x2;
		float x5 = x3 * x2;

		float r = 0.13572138f + 4.61539260f * x - 42.66032258f * x2 + 132.13108234f * x3 - 152.94239396f * x4 + 59.28637943f * x5;
		float g = 0.09140261f + 2.19418839f * x + 4.84296658f * x2 - 14.18503333f * x3 + 4.27729857f * x4 + 2.82956604f * x5;
		float b = 0.10667330f + 12.64194608f * x - 60.58204836f * x2 + 110.36276771f * x3 - 89.90310912f * x4 + 27.34824973f * x5;

		float alpha = dmui::ui::GetStyleColor(dmui::ui::Color::kWindowBg).w;

		return Vec4{ std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), alpha };
	}

	void ProfilingRenderer::TextHeat(const char* fmt, float value, float maxValue)
	{
		const Vec4 bg = HeatColor(value, maxValue);
		dmui::ui::TableSetBgColor(dmui::ui::TableBgTarget::kCell, dmui::ui::GetColorU32(bg));
		dmui::ui::TextColored(DefaultTextColor(), fmt, value);
	}

	void ProfilingRenderer::RenderTimingModeToggle()
	{
		// FO4: DmUI has no RadioButton; a two-button toggle picks the mode.
		dmui::ui::PushID("ProfilingTimingMode");
		const auto option = [](const char* a_label, TimingMode a_mode) {
			const bool selected = timingMode == a_mode;
			const auto fill = selected ? dmui::ui::Color::kButtonActive : dmui::ui::Color::kFrameBg;
			dmui::ui::PushStyleColor(dmui::ui::Color::kButton, dmui::ui::GetStyleColor(fill));
			if (dmui::ui::Button(a_label) && !selected) {
				timingMode = a_mode;
				timeSinceLastUpdate = kStatsRefreshSeconds;
			}
			dmui::ui::PopStyleColor();
		};
		option("GPU", TimingMode::GPU);
		dmui::ui::SameLine();
		option("CPU", TimingMode::CPU);
		dmui::ui::PopID();
	}

	void ProfilingRenderer::SetupTimingTableColumns(bool includePercentColumn)
	{
		const float scale = Util::GetUIScale();
		// Timings sort slowest first on the first click, names A to Z.
		constexpr auto metricFlags = TableColumnFlags::kWidthFixed | TableColumnFlags::kPreferSortDescending;
		dmui::ui::TableSetupColumn("Pass", TableColumnFlags::kWidthStretch, 3.0f);
		dmui::ui::TableSetupColumn("Avg", metricFlags, kTimingTableMetricColumnWidth * scale);
		dmui::ui::TableSetupColumn("P95", metricFlags, kTimingTableMetricColumnWidth * scale);
		dmui::ui::TableSetupColumn("P99", metricFlags, kTimingTableMetricColumnWidth * scale);
		if (includePercentColumn)
			dmui::ui::TableSetupColumn("%", metricFlags, kTimingTablePercentColumnWidth * scale);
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
			a_graph.Render(tasks, kMainGraphLegendWidth, kMainGraphHeight, kMainGraphMinFrameTimeSec);
	}

	void ProfilingRenderer::GraphState::Render(const std::vector<legit::ProfilerTask>& tasks, float baseLegendWidth, float baseHeight, float minFrameTimeSec)
	{
		if (gate.ShouldSample())
			graph.LoadFrameData(tasks.data(), tasks.size());

		const float maxFrameTimeSec = std::max(graph.GetPeakFrameTime() * kGraphHeadroomScale, minFrameTimeSec);
		const auto layout = GetGraphLayout(dmui::ui::GetContentRegionAvail().x, baseLegendWidth, baseHeight);

		graph.RenderTimings(layout.graphWidth, layout.legendWidth, layout.height, 0, maxFrameTimeSec, layout.uiScale);

		dmui::ui::Spacing();
	}

	void ProfilingRenderer::RenderStatistics(Surface a_surface, std::span<const std::string> a_hiddenGroups)
	{
		const bool showTable = a_surface == Surface::kPage;
		const bool showModeToggle = showTable;
		render::profiling::KeepActive();
		auto& profiler = render::profiling::GetProfiler();

		bool cpuMode = (timingMode == TimingMode::CPU);
		if (showModeToggle) {
			RenderTimingModeToggle();
			cpuMode = (timingMode == TimingMode::CPU);
			dmui::ui::Separator();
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
			dmui::ui::TextDisabled("%s", "No timing data available (enter game world)");
			return;
		}

		RenderGraph(showTable ? gpuGraph : overlayGraph, a_hiddenGroups);

		if (showTable) {
			float availHeight = dmui::ui::GetContentRegionAvail().y - dmui::ui::GetFrameHeight();

			if (dmui::ui::BeginTable("##Profiler", 5,
					dmui::ui::TableFlags::kBordersInnerV | dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kPadOuterX | dmui::ui::TableFlags::kScrollY |
						dmui::ui::TableFlags::kSortable | dmui::ui::TableFlags::kSortTristate,
					Vec2{ 0.0f, availHeight })) {
				dmui::ui::TableSetupScrollFreeze(0, 1);
				SetupTimingTableColumns(true);
				dmui::ui::TableHeadersRow();

				// Groups sort among themselves and each group's passes within it. No
				// active sort (the tristate's third click) keeps the order the passes ran in.
				const Util::TableSortSpec sort = Util::ReadTableSortSpec();
				const auto groupSorts = TimingRowSorts<GroupEntry>([](const GroupEntry& a_group) -> const std::string& { return a_group.name; },
					[](const GroupEntry& a_group) { return std::array{ a_group.totalAvgMs, a_group.totalP95Ms, a_group.totalP99Ms }; });
				const auto passSorts = TimingRowSorts<PassEntry>([](const PassEntry& a_pass) -> const std::string& { return a_pass.label; },
					[](const PassEntry& a_pass) { return std::array{ a_pass.avgMs, a_pass.p95Ms, a_pass.p99Ms }; });
				std::vector<const GroupEntry*> groups;
				groups.reserve(cachedGroups.size());
				for (const auto& group : cachedGroups)
					groups.push_back(&group);
				Util::SortTableRows(groups, sort, groupSorts);

				const auto metrics = [](float a_avg, float a_p95, float a_p99, bool a_external = false) {
					const auto& max = a_external ? cachedExternalMax : cachedMax;
					(void)dmui::ui::TableNextColumn();
					TextHeat("%.3f", a_avg, max.avgMs);
					(void)dmui::ui::TableNextColumn();
					TextHeat("%.3f", a_p95, max.p95Ms);
					(void)dmui::ui::TableNextColumn();
					TextHeat("%.3f", a_p99, max.p99Ms);
					(void)dmui::ui::TableNextColumn();
					if (!a_external && cachedTotalAvgMs > 0.0f)
						TextHeat("%5.1f", (a_avg / cachedTotalAvgMs) * 100.0f, 100.0f);
				};

				for (const GroupEntry* groupRow : groups) {
					const auto& group = *groupRow;
					dmui::ui::TableNextRow();
					(void)dmui::ui::TableNextColumn();

					if (group.passes.empty()) {
						dmui::ui::TextUnformatted(group.name.c_str());
						metrics(group.totalAvgMs, group.totalP95Ms, group.totalP99Ms);
					} else {
						bool open = GroupNode(group.name, expandedGroups);
						metrics(group.totalAvgMs, group.totalP95Ms, group.totalP99Ms, group.external);
						if (open) {
							std::vector<const PassEntry*> passes;
							passes.reserve(group.passes.size());
							for (const auto& pass : group.passes)
								passes.push_back(&pass);
							Util::SortTableRows(passes, sort, passSorts);
							for (const PassEntry* passRow : passes) {
								const auto& pass = *passRow;
								dmui::ui::TableNextRow();
								(void)dmui::ui::TableNextColumn();
								dmui::ui::Indent();
								dmui::ui::TextUnformatted(pass.label.c_str());
								dmui::ui::Unindent();
								metrics(pass.avgMs, pass.p95Ms, pass.p99Ms, pass.external);
							}
						}
					}
				}
				dmui::ui::EndTable();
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
		const auto& theme = dmui::ui::GetThemeColors();
		const float cost = timings.totalAvgMs;
		const auto color = cost < kFeatureCostGoodMs ? theme.success : cost < kFeatureCostWarningMs ? theme.warning :
		                                                                                              theme.error;
		dmui::ui::TextColored(color, "%s", std::format("{} {:.{}f} ms", timingMode == TimingMode::CPU ? "CPU" : "GPU", cost, cost < 0.1f ? 3 : 2).c_str());
		if (!dmui::ui::BeginItemTooltip())
			return;
		for (const auto& e : timings.entries)
			dmui::ui::Text("%.3f ms  %s", e.avgMs, e.label.c_str());
		dmui::ui::EndTooltip();
	}

	void ProfilingRenderer::RenderFeatureTimers(const std::string& featurePrefix)
	{
		RenderTimingModeToggle();

		const auto timings = CollectFeatureTimings(featurePrefix);
		const auto& entries = timings.entries;
		if (entries.empty()) {
			dmui::ui::TextDisabled("%s", "No timing data");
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

		featureGraphs[featurePrefix].Render(tasks, kFeatureGraphLegendWidth, kFeatureGraphHeight, kFeatureGraphMinFrameTimeSec);

		if (dmui::ui::BeginTable("##FeatureTimers", 4, dmui::ui::TableFlags::kBordersInnerV | dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kPadOuterX | dmui::ui::TableFlags::kSortable | dmui::ui::TableFlags::kSortTristate)) {
			SetupTimingTableColumns(false);
			dmui::ui::TableHeadersRow();

			// The Total row stays last whatever the order.
			std::vector<const FeatureTimerEntry*> rows;
			rows.reserve(entries.size());
			for (const auto& e : entries)
				rows.push_back(&e);
			Util::SortTableRows(rows, Util::ReadTableSortSpec(),
				TimingRowSorts<FeatureTimerEntry>([](const FeatureTimerEntry& a_entry) -> const std::string& { return a_entry.label; },
					[](const FeatureTimerEntry& a_entry) { return std::array{ a_entry.avgMs, a_entry.p95Ms, a_entry.p99Ms }; }));

			for (const FeatureTimerEntry* row : rows) {
				const auto& e = *row;
				dmui::ui::TableNextRow();
				(void)dmui::ui::TableNextColumn();
				dmui::ui::TextUnformatted(e.label.c_str());
				(void)dmui::ui::TableNextColumn();
				TextHeat("%.3f", e.avgMs, timings.max.avgMs);
				(void)dmui::ui::TableNextColumn();
				TextHeat("%.3f", e.p95Ms, timings.max.p95Ms);
				(void)dmui::ui::TableNextColumn();
				TextHeat("%.3f", e.p99Ms, timings.max.p99Ms);
			}

			dmui::ui::TableNextRow();
			(void)dmui::ui::TableNextColumn();
			const auto totalColor = dmui::ui::GetThemeColors().info;
			dmui::ui::TextColored(totalColor, "%s", "Total");
			(void)dmui::ui::TableNextColumn();
			dmui::ui::TextColored(totalColor, "%.3f", timings.totalAvgMs);
			(void)dmui::ui::TableNextColumn();
			dmui::ui::TextColored(totalColor, "%.3f", timings.totalP95Ms);
			(void)dmui::ui::TableNextColumn();
			dmui::ui::TextColored(totalColor, "%.3f", timings.totalP99Ms);

			dmui::ui::EndTable();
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
