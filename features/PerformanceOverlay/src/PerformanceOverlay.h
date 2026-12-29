#pragma once

#include "ABComparison.h"
#include "Feature.h"
#include "OverlayStyles.h"
#include "PerformanceOverlaySettings.h"
#include "Utils/GraphSampleGate.h"
#include <DearModdingUI/API.h>
#include <DearModdingUI/UI.h>
#include <Features/PerformanceOverlay/CircularBuffer.h>
#include <Profiler.h>
#include <deque>
#include <expected>

namespace cs::features
{
	class PerformanceOverlay : public Feature
	{
	public:
		static PerformanceOverlay* GetSingleton();
		std::string_view GetName() const override { return "PerformanceOverlay"; }
		std::string_view GetDisplayName() const override { return "Performance Overlay"; }
		std::string GetFeatureSummary() const override { return "FPS, frame times, draw calls, VRAM usage, and shader performance."; }
		bool SupportsEnableToggle() const override { return false; }
		bool IsInFeatureList() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kUtility; }
		void Load() override;
		void OnDataLoaded() override;
		void OnRuntimeQuarantined(std::string_view, std::string_view) noexcept override;
		void DrawSettings() override;
		void DrawOverlay() override;
		bool IsOverlayActive() const override { return settings.ShowInOverlay; }
		void ToggleOverlay();
		void RestoreDefaultSettings() override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink&) const override;
		void TickHostFrame(std::uint64_t a_vramUsedBytes, std::uint64_t a_vramBudgetBytes);
		// An empty variant runs the custom-shaders cost comparison.
		std::expected<void, std::string> StartComparison(const performance_overlay::ABComparison::Variant&, const performance_overlay::ABComparison::RunOptions&);
		std::expected<void, std::string> StopComparison();
		const performance_overlay::ABComparison& Comparison() const noexcept { return _comparison; }
		DMUI_ManagedOverlayOptions ManagedOverlayOptions() const noexcept;
		const std::string& SuggestedToggleHotkey() const noexcept { return settings.toggleHotkey; }
		using Settings = performance_overlay::Settings;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

	private:
		// Not shared: skips presets, A/B and Remote Control.
		settings::LiveSettings<performance_overlay::kSchema> _live{ { .normalize = [](Settings& a_settings) { a_settings.NormalizeHiddenGroups(); },
			.shared = false } };

	public:
		const Settings& settings = _live.Get();

	private:
		void DrawGroupFilter(cs::settings::SettingsEdit&, Settings& a_draft);
		void DrawDrawCalls(const std::vector<DrawCallRow>&);
		performance_overlay::OverlayMetrics CollectMetrics() const;
		void UpdateGraphValues();
		void AccumulateFrameGeneration(double a_decay);
		void ResetFrameStats();
		void AccumulatePresentTime();
		bool FramesCapped() const;
		void AccumulateFrameStats();
		void UpdateFrameStats();
		// The total is raw for comparisons and smoothed for the on-screen rows.
		std::vector<DrawCallRow> BuildRows(float a_totalMs) const;

		CircularBuffer<float> _history{ 600 }, _postHistory{ 600 };
		LARGE_INTEGER _frequency{}, _lastFrame{}, _overlayFrequency{}, _lastUpdate{};
		float _frameMs{}, _fps{}, _displayMs{}, _displayFps{};
		float _updateTimer{};
		float _graphMax = 50.0f;
		float _averageMs{}, _refreshHz{};
		// Both sums decay with wall time, so smoothing is frame-rate independent.
		double _smoothTimeSumMs{}, _smoothFrameWeight{};
		LARGE_INTEGER _presentStart{};
		float _smoothPresentMs{};
		std::deque<float> _windowFrameMs;
		double _windowSumMs{};
		float _windowAvgMs{}, _windowP99Ms{}, _windowFastestMs{}, _windowSlowestMs{};
		// Measured by the last draw; the host sizes the window from it.
		dmui::ui::Vec2 _overlaySize{};
		// Whether the last frame showed A/B results, which need more width.
		bool _comparisonShown{};
		bool _frameGeneration{}, _postMeasured{}, _postBaseline{};
		float _postMultiplier = Settings::kFrameGenerationMultiplier;
		std::uint64_t _presentedFrames{}, _dispatches{};
		double _smoothPresented{}, _smoothDispatches{};
		std::uint64_t _vramUsed{}, _vramBudget{};
		performance_overlay::ABComparison _comparison{ *this };
		Util::GraphSampleGate _graphGate;
		std::uint64_t _hostTick{};
	};
}
