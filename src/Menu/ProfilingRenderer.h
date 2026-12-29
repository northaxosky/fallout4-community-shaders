#pragma once

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <DearModdingUI/UI.h>

#include "Profiler.h"
#include "Utils/GraphSampleGate.h"
#include "Utils/LegitProfiler.h"
#include "Utils/UI.h"

namespace cs
{
	/**
	 * @brief Renders GPU and CPU profiling statistics, timing graphs, and per-feature timer breakdowns.
	 *
	 * Provides the Profiling page in the menu with frame time graphs, sortable
	 * timing tables grouped by rendering pass, and per-feature timer views that
	 * can be embedded in individual feature settings panels.
	 */
	class ProfilingRenderer
	{
	public:
		/** @brief Selects whether profiling displays GPU or CPU timing data. */
		enum class TimingMode
		{
			GPU,
			CPU
		};

		/** @brief Where the statistics draw; each surface keeps its own graph. */
		enum class Surface
		{
			kPage,    ///< Full view: mode toggle, graph, and pass table.
			kOverlay  ///< Compact view: the graph alone.
		};

		/**
		 * @brief Renders the profiling statistics view for a surface.
		 *
		 * The page shows a GPU/CPU mode toggle, a frame time graph, and a grouped table of
		 * per-pass timing statistics with average, P95, and P99 columns.
		 *
		 * @param surface Which view to draw.
		 * @param hiddenGroups Groups left out of this view's graph.
		 */
		static void RenderStatistics(Surface surface = Surface::kPage, std::span<const std::string> hiddenGroups = {});

		/** @brief Sorted names of the groups in the current profiler results. */
		static std::vector<std::string> CurrentGroups();

		/**
		 * @brief Renders timer entries for a specific feature as an inline graph and table.
		 *
		 * Filters profiler results to those matching the given feature prefix and
		 * displays them with a dedicated per-feature timing graph.
		 *
		 * @param featurePrefix The profiler timer name prefix identifying the feature
		 *        (e.g. "ScreenSpaceGI").
		 */
		static void RenderFeatureTimers(const std::string& featurePrefix);

		/**
		 * @brief Checks whether any profiler timer results exist for the given feature.
		 *
		 * @param featurePrefix The profiler timer name prefix to search for.
		 * @return true if at least one timer result matches the prefix, false otherwise.
		 */
		static bool HasFeatureTimers(const std::string& featurePrefix);

		// False when every pass runs on another GPU timeline.
		static bool HasFeatureCost(const std::string& featurePrefix);
		// One line: the average cost of the feature's own passes, colored by size.
		static void RenderFeatureCost(const std::string& featurePrefix);

	private:
		static inline TimingMode timingMode = TimingMode::GPU;
		static inline double timeSinceLastUpdate = 0.0;
		static inline double lastFrameTime = 0.0;

		struct PassEntry
		{
			std::string label;
			float avgMs;
			float p95Ms;
			float p99Ms;
			// Timed on another GPU timeline: listed, but in no total or share.
			bool external = false;
		};
		struct GroupEntry
		{
			std::string name;
			float totalAvgMs = 0.0f;
			float totalP95Ms = 0.0f;
			float totalP99Ms = 0.0f;
			// Every row is external: the header sums them, outside the grand total.
			bool external = false;
			std::vector<PassEntry> passes;
		};
		static inline float cachedTotalAvgMs = 0.0f;
		static inline float cachedTotalP95Ms = 0.0f;
		static inline float cachedTotalP99Ms = 0.0f;
		struct TimingMax
		{
			float avgMs = 0.0f;
			float p95Ms = 0.0f;
			float p99Ms = 0.0f;

			void Include(float a_avg, float a_p95, float a_p99)
			{
				avgMs = std::max(avgMs, a_avg);
				p95Ms = std::max(p95Ms, a_p95);
				p99Ms = std::max(p99Ms, a_p99);
			}
		};
		static inline TimingMax cachedMax;
		static inline TimingMax cachedExternalMax;
		static inline std::vector<GroupEntry> cachedGroups;
		// FO4: DmUI has no tree nodes, so the expanded groups are kept here.
		static inline std::unordered_set<std::string> expandedGroups;

		struct PassStatistics
		{
			float avgMs;
			float p95Ms;
			float p99Ms;
			float cpuAvgMs;
			float cpuP95Ms;
			float cpuP99Ms;
		};

		struct GraphState
		{
			ImGuiUtils::ProfilerGraph graph;
			Util::GraphSampleGate gate;
			double lastStatisticsUpdate = -1.0;
			std::unordered_map<std::string, PassStatistics> statistics;

			// User-provided so the static members below can default-construct it in-class.
			GraphState() :
				graph(Profiler::kHistorySize) {}

			/** @brief Records this frame's tasks (if the gate allows) and renders the graph. */
			void Render(const std::vector<legit::ProfilerTask>& tasks, float baseLegendWidth, float baseHeight, float minFrameTimeSec);
		};
		struct FeatureTimerEntry
		{
			std::string label;
			float timeMs;
			float avgMs;
			float p95Ms;
			float p99Ms;
			bool external;
		};
		struct FeatureTimings
		{
			std::vector<FeatureTimerEntry> entries;
			// Without the external passes.
			float totalAvgMs = 0.0f;
			float totalP95Ms = 0.0f;
			float totalP99Ms = 0.0f;
			TimingMax max;
		};
		static FeatureTimings CollectFeatureTimings(const std::string& featurePrefix);
		static inline GraphState gpuGraph;
		static inline GraphState overlayGraph;
		static inline std::unordered_map<std::string, GraphState> featureGraphs;

		static inline std::unordered_map<std::string, dmui::ui::Color32> groupColorMap;
		static inline size_t nextColorIndex = 0;

		static dmui::ui::Color32 GetGroupColor(const std::string& groupName);
		static dmui::ui::Vec4 HeatColor(float value, float maxValue);
		static void TextHeat(const char* fmt, float value, float maxValue);
		static void RenderTimingModeToggle();
		static void SetupTimingTableColumns(bool includePercentColumn);
		static void RenderGraph(GraphState& graph, std::span<const std::string> hiddenGroups);
		static std::string GetFeatureTimerPrefix(const std::string& featurePrefix);
		static bool IsFeatureTimerResult(const Profiler::TimerResult& result, std::string_view prefix);
	};
}
