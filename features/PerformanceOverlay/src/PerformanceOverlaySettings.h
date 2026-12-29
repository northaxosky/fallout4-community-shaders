#pragma once

#include "Settings/SettingsSchema.h"

#include <algorithm>
#include <array>

namespace cs::features::performance_overlay
{
	enum class OverlayStyle
	{
		kClassic,
		kOSD,
		kCompactBar,
		kAnalysis,
		kMinimal
	};

	inline constexpr std::array kOverlayStyles{
		settings::Choice{ "Classic", OverlayStyle::kClassic },
		settings::Choice{ "OSD", OverlayStyle::kOSD },
		settings::Choice{ "Compact Bar", OverlayStyle::kCompactBar },
		settings::Choice{ "Analysis", OverlayStyle::kAnalysis },
		settings::Choice{ "Minimal", OverlayStyle::kMinimal }
	};

	struct Settings
	{
		static constexpr float kSmoothingFactor = 0.15f;
		static constexpr float kFrameTimeGoodThreshold = 2.0f;
		static constexpr float kFrameTimeWarningThreshold = 5.0f;
		static constexpr float kCostPerCallGoodThreshold = 0.05f;
		static constexpr float kCostPerCallWarningThreshold = 0.2f;
		static constexpr float kMicrosecondThreshold = 0.01f;
		static constexpr float kPercentDisplayThreshold = 0.01f;
		static constexpr float kGraphSpreadMultiplier = 2.0f;
		static constexpr float kGraphMinSpread = 2.0f;
		static constexpr float kGraphMaxSpread = 20.0f;
		static constexpr float kFrameGenerationMultiplier = 2.0f;
		static constexpr float kStatsWindowSeconds = 5.0f;
		static constexpr float kStatsMinSeconds = 1.0f;
		static constexpr float kMinSmoothingSeconds = 0.01f;
		static constexpr float kMinStatsRefreshSeconds = 0.25f;
		// Content widths in pixels at the baseline font size.
		static constexpr float kClassicWidth = 320.0f;
		static constexpr float kClassicTableWidth = 460.0f;
		static constexpr float kComparisonWidth = 620.0f;
		// A frame this many times the smoothed frametime is a stutter.
		static constexpr float kStutterRatio = 2.0f;

		bool ShowInOverlay = false;
		bool ShowDrawCalls = true;
		bool ShowCSPasses = true;
		bool ShowVRAM = true;
		bool ShowFPS = true;
		bool ShowPreFGFrameTimeGraph = true;
		bool ShowPostFGFrameTimeGraph = true;
		float UpdateInterval = 0.5f;
		int FrameHistorySize = 600;
		float TextSize = 1.0f;
		float BackgroundOpacity = 0.5f;
		bool ShowBorder = true;
		OverlayStyle Style = OverlayStyle::kClassic;
		float TargetFPS = 60.0f;
		bool ColorCodeValues = true;
		bool HighlightStutters = true;
		settings::StringList HiddenProfilerGroups;
		std::string toggleHotkey = "F10";

		void NormalizeHiddenGroups()
		{
			std::ranges::sort(HiddenProfilerGroups);
			HiddenProfilerGroups.erase(std::ranges::unique(HiddenProfilerGroups).begin(), HiddenProfilerGroups.end());
		}
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "ShowInOverlay", "Show Overlay", &Settings::ShowInOverlay }.Help("The overlay hotkey switches this too, and it stays set for the next launch."),
			settings::Field{ "ShowDrawCalls", "Show Draw Calls", &Settings::ShowDrawCalls },
			settings::Field{ "ShowCSPasses", "Show CS Render Passes", &Settings::ShowCSPasses },
			settings::Field{ "ShowVRAM", "Show VRAM Usage", &Settings::ShowVRAM },
			settings::Field{ "ShowFPS", "Show FPS Counter", &Settings::ShowFPS },
			settings::Field{ "ShowPreFGFrameTimeGraph", "Show Pre-FG Frametime Graph", &Settings::ShowPreFGFrameTimeGraph },
			settings::Field{ "ShowPostFGFrameTimeGraph", "Show Post-FG Frametime Graph", &Settings::ShowPostFGFrameTimeGraph },
			settings::Field{ "UpdateInterval", "FPS Smoothing", &Settings::UpdateInterval, settings::Range{ 0.001f, 2.0f } },
			settings::Field{ "FrameHistorySize", "Frame History Size", &Settings::FrameHistorySize, settings::Range{ 120, 1800 } },
			settings::Field{ "TextSize", "Text Size", &Settings::TextSize, settings::Range{ 0.8f, 1.2f } },
			settings::Field{ "BackgroundOpacity", "Background Opacity", &Settings::BackgroundOpacity, settings::Range{ 0.0f, 1.0f } },
			settings::Field{ "ShowBorder", "Show Border", &Settings::ShowBorder },
			settings::ChoiceField{ "Style", "Style", &Settings::Style, kOverlayStyles },
			settings::Field{ "TargetFPS", "Target FPS", &Settings::TargetFPS, settings::Range{ 30.0f, 360.0f } }.Help("The frame rate you aim for. Readouts turn amber below 95% of it and red below 75%, and the graph draws a line at its frametime."),
			settings::Field{ "ColorCodeValues", "Color-Code Values", &Settings::ColorCodeValues }.Help("Colors frame rates by the target, and VRAM as it nears its budget."),
			settings::Field{ "HighlightStutters", "Highlight Stutters", &Settings::HighlightStutters }.Help("Draws graph spikes red when a frame takes more than twice the smoothed frametime."),
			settings::StringListField<Settings>{ "HiddenProfilerGroups", "Hidden Profiler Groups", &Settings::HiddenProfilerGroups }.Help("Profiler groups left out of the overlay's pass graph."),
			settings::Field{ "toggle_hotkey", "Suggested overlay toggle binding; the host's saved override takes precedence.", &Settings::toggleHotkey } }
	};
}
