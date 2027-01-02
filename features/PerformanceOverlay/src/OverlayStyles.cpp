#include "OverlayStyles.h"

#include "Utils/PerfUtils.h"
#include "Utils/UI.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cs::features::performance_overlay
{
	namespace
	{
		using ui::Fade;
		using ui::Vec2;

		struct Palette
		{
			std::uint32_t label, value, unit, graph, background;
			float fillAlpha;
		};

		// One hue per Analysis row, so metrics can be told apart at a glance.
		constexpr auto kFrameColor = ui::Pack({ 1.0f, 0.85f, 0.30f });
		constexpr auto kFpsColor = ui::Pack({ 0.45f, 0.85f, 0.55f });
		constexpr auto kLowColor = ui::Pack({ 0.40f, 0.80f, 1.0f });
		constexpr auto kPostColor = ui::Pack({ 0.75f, 0.55f, 1.0f });
		constexpr auto kVRAMColor = ui::Pack({ 0.95f, 0.45f, 0.85f });
		constexpr auto kDrawCallColor = ui::Pack({ 0.85f, 0.85f, 0.85f });

		// The host gives no color for its rules and borders.
		std::uint32_t RuleColor() { return Fade(ui::Theme().muted, 0.22f); }
		std::uint32_t BorderColor() { return Fade(ui::Theme().muted, 0.28f); }

		// The theme's disabled text fades into the scene behind the overlay.
		std::uint32_t DimTextColor()
		{
			const auto theme = ui::Theme();
			return ui::Mix(theme.windowBackground | 0xFFu, theme.text, 0.7f);
		}

		Palette ThemePalette()
		{
			const auto theme = ui::Theme();
			const auto dim = DimTextColor();
			return { dim, theme.text, dim, theme.accent, theme.windowBackground | 0xFFu, 0.18f };
		}

		Palette OSDPalette()
		{
			constexpr auto kAmber = ui::Pack({ 1.0f, 0.62f, 0.12f });
			return { kAmber, ui::Pack({ 0.96f, 0.96f, 0.96f }), ui::Pack({ 0.70f, 0.70f, 0.70f }), kAmber, ui::Pack({ 0.0f, 0.0f, 0.0f }), 0.18f };
		}

		Palette AnalysisPalette()
		{
			const auto dim = DimTextColor();
			return { dim, ui::Theme().text, dim, kFpsColor, ui::Pack({ 0.03f, 0.03f, 0.05f }), 0.14f };
		}

		float TextWidth(std::string_view a_text)
		{
			return ui::MeasureText(a_text).x;
		}

		float WidestText(std::initializer_list<std::string_view> a_texts)
		{
			float width = 0.0f;
			for (const auto text : a_texts)
				width = std::max(width, TextWidth(text));
			return width;
		}

		// Dashes hold the slot while a statistic warms up.
		std::string NumberOrDash(float a_value, int a_decimals)
		{
			return a_value > 0.0f ? std::format("{:.{}f}", a_value, a_decimals) : "--";
		}

		float FpsOf(float a_ms)
		{
			return a_ms > 0.0f ? Util::CalcFPS(a_ms) : 0.0f;
		}

		// Good from 95% of the target, warning from 75%, bad below.
		std::uint32_t RateColor(float a_fps, const Settings& a_settings, std::uint32_t a_neutral)
		{
			if (!a_settings.ColorCodeValues || a_fps <= 0.0f)
				return a_neutral;
			const auto theme = ui::Theme();
			return a_fps >= a_settings.TargetFPS * 0.95f ? theme.success :
			       a_fps >= a_settings.TargetFPS * 0.75f ? theme.warning :
			                                               theme.error;
		}

		struct VRAM
		{
			float usedGB, budgetGB, fraction;
		};

		VRAM VRAMOf(const OverlayMetrics& a_metrics)
		{
			constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;
			const double used = static_cast<double>(a_metrics.vramUsed), budget = static_cast<double>(a_metrics.vramBudget);
			return { static_cast<float>(used / kBytesPerGB), static_cast<float>(budget / kBytesPerGB), static_cast<float>(used / budget) };
		}

		std::string VRAMReadout(const VRAM& a_vram)
		{
			return std::format("{:.2f} / {:.2f} GB  ({:.0f}%)", a_vram.usedGB, a_vram.budgetGB, a_vram.fraction * 100.0f);
		}

		std::uint32_t VRAMColor(float a_fraction, std::uint32_t a_neutral)
		{
			const auto theme = ui::Theme();
			return a_fraction >= 0.95f ? theme.error : a_fraction >= 0.85f ? theme.warning :
			                                                                 a_neutral;
		}

		void DrawUsageBar(OverlayCanvas& a_canvas, float a_height, float a_fraction, std::uint32_t a_color)
		{
			a_canvas.Line(a_height);
			const float width = a_canvas.Width(), filled = width * std::clamp(a_fraction, 0.0f, 1.0f);
			a_canvas.Draw(0.0f, [=](ui::Shapes& a_shapes, Vec2 a_min) {
				const float bottom = a_min.y + a_height, rounding = a_height * 0.5f;
				a_shapes.RectFilled(a_min, { a_min.x + width, bottom }, Fade(a_color, 0.2f), rounding);
				if (filled > 0.0f)
					a_shapes.RectFilled(a_min, { a_min.x + filled, bottom }, a_color, rounding);
			});
		}

		// Values sit right-aligned in fixed slots, so changing digits move nothing.
		struct RowLayout
		{
			float label{}, value{}, unit{}, gap{};

			float CellWidth() const { return value + (unit > 0.0f ? gap * 0.5f + unit : 0.0f); }
			float Width(int a_cells) const { return label + CellWidth() * static_cast<float>(a_cells) + gap * static_cast<float>(a_cells - 1); }
		};

		struct Cell
		{
			std::string value;
			std::string_view unit;
			std::uint32_t color;
		};

		void DrawRow(OverlayCanvas& a_canvas, const RowLayout& a_layout, std::string_view a_label, std::uint32_t a_labelColor,
			std::uint32_t a_unitColor, std::span<const Cell> a_cells)
		{
			a_canvas.Line();
			a_canvas.Text(0.0f, a_label, a_labelColor);
			float x = a_layout.label;
			for (const auto& cell : a_cells) {
				a_canvas.TextRight(x + a_layout.value, cell.value, cell.color);
				if (!cell.unit.empty())
					a_canvas.Text(x + a_layout.value + a_layout.gap * 0.5f, cell.unit, a_unitColor);
				x += a_layout.CellWidth() + a_layout.gap;
			}
		}

		struct GraphSource
		{
			const CircularBuffer<float>& history;
			float smoothMs, maxMs;
			bool post;
		};

		// The graphs the toggles ask for; single-line styles take the first.
		std::vector<GraphSource> GraphSources(const OverlayMetrics& a_metrics, const Settings& a_settings, bool a_firstOnly = false)
		{
			std::vector<GraphSource> sources;
			if (!a_settings.ShowFPS)
				return sources;
			const float maxMs = std::max(a_metrics.graphMaxMs, a_metrics.frameMs * Settings::kStutterRatio);
			if (a_settings.ShowPreFGFrameTimeGraph)
				sources.push_back({ a_metrics.history, a_metrics.frameMs, maxMs, false });
			if (a_metrics.frameGeneration && a_settings.ShowPostFGFrameTimeGraph && (sources.empty() || !a_firstOnly))
				sources.push_back({ a_metrics.postHistory, a_metrics.frameMs / a_metrics.postMultiplier, maxMs / a_metrics.postMultiplier, true });
			return sources;
		}

		// A color with zero alpha, or a zero time, leaves that mark out.
		struct GraphOptions
		{
			std::uint32_t line{}, fill{}, target{}, frame{};
			float targetMs{}, stutterMs{};
			float thickness = 1.0f;
			bool fpsGuides{};
		};

		GraphOptions StyledGraph(const Palette& a_palette, const GraphSource& a_source, const Settings& a_settings, float a_thickness)
		{
			return {
				.line = a_palette.graph,
				.fill = Fade(a_palette.graph, a_palette.fillAlpha),
				.target = Fade(a_palette.unit, 0.35f),
				.targetMs = 1000.0f / a_settings.TargetFPS,
				.stutterMs = a_settings.HighlightStutters ? a_source.smoothMs * Settings::kStutterRatio : 0.0f,
				.thickness = std::max(1.0f, a_thickness)
			};
		}

		void DrawFpsGuides(ui::Shapes& a_shapes, Vec2 a_min, Vec2 a_max, float a_maxMs, float a_fontSize)
		{
			const float labelSize = a_fontSize * 0.75f, inset = a_fontSize * 0.25f;
			const auto lineColor = Fade(RuleColor(), 0.6f), labelColor = DimTextColor();
			for (const float fps : { 30.0f, 60.0f, 120.0f }) {
				const float ms = 1000.0f / fps;
				const float y = std::floor(a_max.y - ms / a_maxMs * (a_max.y - a_min.y)) + 0.5f;
				// Skip a line whose label would not fit above it.
				if (y - labelSize < a_min.y)
					continue;
				a_shapes.Line({ a_min.x, y }, { a_max.x, y }, lineColor);
				const auto label = std::format("{:.0f} FPS", fps);
				a_shapes.Text({ a_max.x - TextWidth(label) * 0.75f - inset, y - labelSize }, labelColor, label, labelSize);
			}
		}

		// Each pixel column shows its slowest frame, so single spikes stay visible.
		void DrawFrameGraph(ui::Shapes& a_shapes, Vec2 a_min, Vec2 a_size, float a_fontSize, const GraphSource& a_source, float a_maxMs, const GraphOptions& a_options)
		{
			if (a_size.x < 2.0f || a_size.y < 2.0f || !(a_maxMs > 0.0f))
				return;
			const Vec2 max{ a_min.x + a_size.x, a_min.y + a_size.y };
			if (a_options.frame) {
				a_shapes.RectFilled(a_min, max, Fade(a_options.frame, 0.15f));
				a_shapes.Rect(a_min, max, a_options.frame);
			}
			const auto toY = [&](float a_ms) { return max.y - std::clamp(a_ms / a_maxMs, 0.0f, 1.0f) * a_size.y; };
			if (a_options.fpsGuides)
				DrawFpsGuides(a_shapes, a_min, max, a_maxMs, a_fontSize);
			if (a_options.targetMs > 0.0f && a_options.targetMs < a_maxMs) {
				const float y = std::floor(toY(a_options.targetMs)) + 0.5f;
				a_shapes.Line({ a_min.x, y }, { max.x, y }, a_options.target);
			}

			const auto samples = a_source.history.GetData();
			const auto oldest = a_source.history.GetHeadIdx();
			const auto columns = static_cast<std::size_t>(a_size.x);
			const auto stutterColor = ui::Theme().error;
			std::vector<Vec2> points;
			points.reserve(columns);
			const auto flush = [&] {
				if (points.size() >= 2)
					a_shapes.Polyline(points, a_options.line, a_options.thickness);
				points.clear();
			};
			for (std::size_t column = 0; column < columns; ++column) {
				const auto begin = column * samples.size() / columns;
				const auto end = std::max(begin + 1, (column + 1) * samples.size() / columns);
				float slowest = 0.0f;
				for (auto i = begin; i < end; ++i)
					slowest = std::max(slowest, samples[(oldest + i) % samples.size()]);
				// The history has not reached this column yet.
				if (!(slowest > 0.0f)) {
					flush();
					continue;
				}
				const Vec2 point{ a_min.x + static_cast<float>(column) + 0.5f, toY(slowest) };
				const bool stutter = a_options.stutterMs > 0.0f && slowest > a_options.stutterMs;
				a_shapes.Line({ point.x, max.y }, point, stutter ? stutterColor : a_options.fill);
				points.push_back(point);
			}
			flush();
		}

		void DrawGraph(OverlayCanvas& a_canvas, float a_x, Vec2 a_size, const GraphSource& a_source, float a_maxMs, const GraphOptions& a_options)
		{
			a_canvas.Draw(a_x, [=, font = a_canvas.FontSize()](ui::Shapes& a_shapes, Vec2 a_min) {
				DrawFrameGraph(a_shapes, a_min, a_size, font, a_source, a_maxMs, a_options);
			});
		}

		void DrawOSD(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics, const Settings& a_settings, const Palette& a_palette)
		{
			const bool post = a_metrics.frameGeneration;
			const float multiplier = a_metrics.postMultiplier;
			const std::string_view rateLabel = post ? "FPS (FG)" : "FPS";
			const float font = a_canvas.FontSize();
			RowLayout layout;
			layout.gap = font * 0.6f;
			layout.label = WidestText({ rateLabel, "Raw", "Avg", "1% Low", "VRAM", "Draws" }) + layout.gap * 2.0f;
			layout.value = TextWidth("0000.0");
			layout.unit = WidestText({ "FPS", "ms", "GB", "%" });
			const auto row = [&](std::string_view a_label, std::initializer_list<Cell> a_cells) {
				DrawRow(a_canvas, layout, a_label, a_palette.label, a_palette.unit, a_cells);
			};
			const auto rate = [&](float a_fps) { return RateColor(a_fps, a_settings, a_palette.value); };

			if (a_settings.ShowFPS) {
				const float shown = a_metrics.fps * multiplier;
				row(rateLabel, { { std::format("{:.0f}", shown), "FPS", rate(shown) },
								   { std::format("{:.1f}", a_metrics.frameMs / multiplier), "ms", a_palette.value } });
				if (post) {
					row("Raw", { { std::format("{:.0f}", a_metrics.fps), "FPS", a_palette.value },
								   { std::format("{:.1f}", a_metrics.frameMs), "ms", a_palette.value } });
				}
				const float average = FpsOf(a_metrics.averageMs) * multiplier, low = FpsOf(a_metrics.p99Ms) * multiplier;
				row("Avg", { { NumberOrDash(average, 0), "FPS", a_palette.value } });
				row("1% Low", { { NumberOrDash(low, 0), "FPS", rate(low) } });
			}
			if (a_settings.ShowVRAM && a_metrics.vramBudget) {
				const auto vram = VRAMOf(a_metrics);
				row("VRAM", { { std::format("{:.2f}", vram.usedGB), "GB", a_palette.value },
								{ std::format("{:.0f}", vram.fraction * 100.0f), "%",
									a_settings.ColorCodeValues ? VRAMColor(vram.fraction, a_palette.value) : a_palette.value } });
			}
			if (a_settings.ShowDrawCalls)
				row("Draws", { { std::format("{:.0f}", a_metrics.drawCalls), "", a_palette.value } });

			for (const auto& source : GraphSources(a_metrics, a_settings)) {
				a_canvas.Line(font * 0.2f);
				a_canvas.Line();
				a_canvas.Text(0.0f, !post ? "Frametime" : source.post ? "Frametime (Post-FG)" :
																		"Frametime (Pre-FG)",
					a_palette.label);
				// The current value sits beside the graph, level with its bottom.
				const auto current = std::format("{:.1f} ms", source.smoothMs);
				const Vec2 size{ std::max(layout.Width(2) - TextWidth("000.0 ms") - layout.gap, font * 8.0f), font * 2.2f };
				a_canvas.Line(size.y);
				DrawGraph(a_canvas, 0.0f, size, source, source.maxMs, StyledGraph(a_palette, source, a_settings, 1.25f * a_canvas.Scale()));
				a_canvas.TextRight(size.x + layout.gap + TextWidth("000.0 ms"), current, a_palette.value, 1.0f, size.y - font);
			}
		}

		void DrawCompactBar(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics, const Settings& a_settings, const Palette& a_palette)
		{
			const float font = a_canvas.FontSize(), spacing = font * 0.3f, groupGap = font * 0.9f;
			const float digit = TextWidth("0");
			const float multiplier = a_metrics.postMultiplier;
			const auto rate = [&](float a_fps) { return RateColor(a_fps, a_settings, a_palette.value); };
			float x = 0.0f;
			a_canvas.Line();
			bool first = true;
			const auto group = [&] {
				if (!std::exchange(first, false)) {
					x += groupGap * 0.5f - spacing;
					a_canvas.Draw(x, [font](ui::Shapes& a_shapes, Vec2 a_top) {
						a_shapes.Line({ a_top.x, a_top.y + font * 0.2f }, { a_top.x, a_top.y + font * 0.8f }, RuleColor());
					});
					x += groupGap * 0.5f;
				}
			};
			const auto label = [&](std::string_view a_text) { x = a_canvas.Text(x, a_text, a_palette.label) + spacing; };
			const auto value = [&](std::string_view a_text, std::uint32_t a_color, int a_digits) {
				x = a_canvas.TextRight(x + digit * static_cast<float>(a_digits), a_text, a_color) + spacing;
			};
			const auto unit = [&](std::string_view a_text) { x = a_canvas.Text(x - spacing * 0.4f, a_text, a_palette.unit) + spacing; };

			if (a_settings.ShowFPS) {
				const float shown = a_metrics.fps * multiplier, low = FpsOf(a_metrics.p99Ms) * multiplier;
				group();
				value(std::format("{:.0f}", shown), rate(shown), 4);
				unit(a_metrics.frameGeneration ? "FPS (FG)" : "FPS");
				group();
				value(std::format("{:.1f}", a_metrics.frameMs / multiplier), a_palette.value, 5);
				unit("ms");
				group();
				label("1%");
				value(NumberOrDash(low, 0), rate(low), 4);
			}
			if (a_settings.ShowVRAM && a_metrics.vramBudget) {
				const auto vram = VRAMOf(a_metrics);
				group();
				label("VRAM");
				value(std::format("{:.1f}/{:.1f}", vram.usedGB, vram.budgetGB), a_palette.value, 9);
				unit("GB");
			}
			if (a_settings.ShowDrawCalls) {
				group();
				label("Draws");
				value(std::format("{:.0f}", a_metrics.drawCalls), a_palette.value, 5);
			}
			for (const auto& source : GraphSources(a_metrics, a_settings, true)) {
				group();
				const Vec2 size{ font * 6.0f, font };
				DrawGraph(a_canvas, x, size, source, source.maxMs, StyledGraph(a_palette, source, a_settings, a_canvas.Scale()));
				a_canvas.Widen(x + size.x);
			}
		}

		void DrawAnalysis(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics, const Settings& a_settings, const Palette& a_palette)
		{
			const float font = a_canvas.FontSize();
			RowLayout layout;
			layout.gap = font * 0.8f;
			layout.label = WidestText({ "Frame ms", "FPS", "1% Low", "Post-FG", "Draw Calls", "VRAM" }) + layout.gap;
			layout.value = TextWidth("00000.0");
			const float width = layout.Width(4);
			a_canvas.Widen(width);
			const auto neutral = a_palette.value;
			const auto row = [&](std::string_view a_label, std::uint32_t a_color, std::initializer_list<Cell> a_cells) {
				DrawRow(a_canvas, layout, a_label, a_color, a_palette.unit, a_cells);
			};
			const auto rate = [&](float a_fps) { return RateColor(a_fps, a_settings, neutral); };
			const auto stat = [](float a_value, int a_decimals, std::uint32_t a_color) { return Cell{ NumberOrDash(a_value, a_decimals), "", a_color }; };

			if (a_settings.ShowFPS) {
				row("", a_palette.label, { { "Now", "", a_palette.label }, { "Avg", "", a_palette.label }, { "Min", "", a_palette.label }, { "Max", "", a_palette.label } });
				const bool stutter = a_settings.ColorCodeValues && a_metrics.slowestMs > a_metrics.frameMs * Settings::kStutterRatio;
				row("Frame ms", kFrameColor, { stat(a_metrics.frameMs, 2, neutral), stat(a_metrics.averageMs, 2, neutral), stat(a_metrics.fastestMs, 2, neutral), stat(a_metrics.slowestMs, 2, stutter ? ui::Theme().error : neutral) });
				const float average = FpsOf(a_metrics.averageMs), slowest = FpsOf(a_metrics.slowestMs);
				const float fastest = FpsOf(a_metrics.fastestMs), low = FpsOf(a_metrics.p99Ms);
				row("FPS", kFpsColor, { stat(a_metrics.fps, 1, rate(a_metrics.fps)), stat(average, 1, rate(average)), stat(slowest, 1, rate(slowest)), stat(fastest, 1, rate(fastest)) });
				row("1% Low", kLowColor, { stat(low, 1, rate(low)) });
				if (a_metrics.frameGeneration) {
					const float m = a_metrics.postMultiplier;
					row("Post-FG", kPostColor, { stat(a_metrics.fps * m, 1, rate(a_metrics.fps * m)), stat(average * m, 1, neutral), stat(slowest * m, 1, neutral), stat(fastest * m, 1, neutral) });
				}
			}
			if (a_settings.ShowDrawCalls)
				row("Draw Calls", kDrawCallColor, { { std::format("{:.0f}", a_metrics.drawCalls), "", neutral } });
			if (a_settings.ShowVRAM && a_metrics.vramBudget) {
				const auto vram = VRAMOf(a_metrics);
				a_canvas.Line();
				a_canvas.Text(0.0f, "VRAM", kVRAMColor);
				a_canvas.TextRight(width, VRAMReadout(vram), neutral);
				DrawUsageBar(a_canvas, std::max(2.0f, font * 0.2f), vram.fraction,
					a_settings.ColorCodeValues ? VRAMColor(vram.fraction, kVRAMColor) : kVRAMColor);
			}

			for (const auto& source : GraphSources(a_metrics, a_settings)) {
				a_canvas.Line(font * 0.25f);
				if (a_metrics.frameGeneration) {
					a_canvas.Line();
					a_canvas.Text(0.0f, source.post ? "Post-FG frametime" : "Pre-FG frametime", source.post ? kPostColor : kFrameColor);
				}
				auto options = StyledGraph(a_palette, source, a_settings, 1.25f * a_canvas.Scale());
				options.target = Fade(ui::Theme().warning, 0.6f);
				options.frame = Fade(a_palette.unit, 0.5f);
				// Room for the target line as well as the spikes.
				const float maxMs = std::max(source.maxMs, options.targetMs * 1.15f);
				const Vec2 size{ width, font * 3.5f };
				a_canvas.Line(size.y);
				DrawGraph(a_canvas, 0.0f, size, source, maxMs, options);
				a_canvas.Line();
				a_canvas.Text(0.0f, std::format("0-{:.1f} ms  |  target {:.0f} FPS ({:.1f} ms)", maxMs, a_settings.TargetFPS, options.targetMs), a_palette.unit);
			}
		}

		void DrawMinimal(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics, const Settings& a_settings, const Palette& a_palette)
		{
			const float font = a_canvas.FontSize();
			const float multiplier = a_metrics.postMultiplier;
			if (a_settings.ShowFPS) {
				constexpr float kNumberScale = 2.4f;
				const float shown = a_metrics.fps * multiplier;
				a_canvas.Line(font * kNumberScale);
				const float right = a_canvas.TextRight(TextWidth("000") * kNumberScale, std::format("{:.0f}", shown),
					RateColor(shown, a_settings, a_palette.value), kNumberScale);
				a_canvas.Text(right + font * 0.3f, a_metrics.frameGeneration ? "FPS (FG)" : "FPS", a_palette.unit, 1.0f, font * (kNumberScale - 1.25f));
				a_canvas.Line();
				a_canvas.Text(0.0f, std::format("{:.1f} ms  |  1% {}", a_metrics.frameMs / multiplier, NumberOrDash(FpsOf(a_metrics.p99Ms) * multiplier, 0)), a_palette.unit);
			}
			if (a_settings.ShowVRAM && a_metrics.vramBudget) {
				const auto vram = VRAMOf(a_metrics);
				a_canvas.Line();
				a_canvas.Text(0.0f, std::format("VRAM {:.1f}/{:.1f} GB", vram.usedGB, vram.budgetGB), a_palette.unit);
			}
			if (a_settings.ShowDrawCalls) {
				a_canvas.Line();
				a_canvas.Text(0.0f, std::format("Draws {:.0f}", a_metrics.drawCalls), a_palette.unit);
			}
			for (const auto& source : GraphSources(a_metrics, a_settings, true)) {
				a_canvas.Widen(font * 6.0f);
				const Vec2 size{ a_canvas.Width(), font * 1.2f };
				a_canvas.Line(size.y);
				DrawGraph(a_canvas, 0.0f, size, source, source.maxMs, StyledGraph(a_palette, source, a_settings, a_canvas.Scale()));
			}
		}

		// Everything that sets one style apart, in OverlayStyle order.
		struct StyleTraits
		{
			const char* hint;
			Palette (*palette)();
			float spacing, rounding, paddingScale;
			void (*draw)(OverlayCanvas&, const OverlayMetrics&, const Settings&, const Palette&);
		};

		constexpr StyleTraits kStyleTraits[]{
			{ "Everything, with the draw call table and the pass graph.", ThemePalette, 3.0f, 6.0f, 1.0f, nullptr },
			{ "Colored labels, neat columns and a frame time graph, like a hardware monitor.", OSDPalette, 2.0f, 0.0f, 1.0f, DrawOSD },
			// Half the vertical padding keeps the bar one slim line.
			{ "One slim line with a small graph. Takes the least room.", ThemePalette, 2.0f, 6.0f, 0.5f, DrawCompactBar },
			{ "Current, average, lowest and highest values from the last 5 seconds, with a graph.", AnalysisPalette, 2.0f, 3.0f, 1.0f, DrawAnalysis },
			{ "One big FPS number, with frame time and 1% low below it.", ThemePalette, 2.0f, 6.0f, 1.0f, DrawMinimal },
		};
		static_assert(std::size(kStyleTraits) == kOverlayStyles.size());

		const StyleTraits& TraitsOf(OverlayStyle a_style)
		{
			return kStyleTraits[std::to_underlying(a_style)];
		}
	}

	OverlayCanvas::OverlayCanvas(const Settings& a_settings, Vec2 a_windowSize) :
		_settings(a_settings), _window(a_windowSize), _fontSize(ui::Metrics().fontSize), _scale(Util::GetUIScale()), _spacing(TraitsOf(a_settings.Style).spacing * _scale)
	{}

	void OverlayCanvas::DrawBackground(Vec2 a_origin, float a_contentWidth)
	{
		const auto& traits = TraitsOf(_settings.Style);
		// The first frame has no measured size, so the next one finds the padding.
		_padding = _window.x > 0.0f ? std::max(0.0f, (_window.x - a_contentWidth) * 0.5f) : 0.0f;
		_paddingBottom = _padding * traits.paddingScale;
		_windowTop = a_origin.y - _padding;
		if (_window.x <= 0.0f || _window.y <= 0.0f)
			return;
		const Vec2 min{ a_origin.x - _padding, a_origin.y - _paddingBottom };
		const Vec2 max{ min.x + _window.x, _windowTop + _window.y };
		const float rounding = traits.rounding * _scale;
		// The window clips its own shapes inside its padding.
		ui::Draw([&](ui::Shapes& a_shapes) {
			// As upstream, Classic without its border has no background either.
			if (_settings.Style != OverlayStyle::kClassic || _settings.ShowBorder)
				a_shapes.RectFilled(min, max, Fade(traits.palette().background, _settings.BackgroundOpacity), rounding);
			if (_settings.ShowBorder)
				a_shapes.Rect(min, max, BorderColor(), rounding, std::max(1.0f, _scale));
		},
			ui::DrawTarget::kBackground);
	}

	void OverlayCanvas::Widen(float a_width) noexcept
	{
		_width = std::max(_width, a_width);
	}

	void OverlayCanvas::Line(float a_height) noexcept
	{
		_top = _bottom + (std::exchange(_started, true) ? _spacing : 0.0f);
		_bottom = _top + a_height;
	}

	void OverlayCanvas::Draw(float a_x, Mark a_mark)
	{
		_marks.push_back({ { a_x, _top }, std::move(a_mark) });
	}

	float OverlayCanvas::Text(float a_x, std::string_view a_text, std::uint32_t a_color, float a_scale, float a_drop)
	{
		const float right = a_x + TextWidth(a_text) * a_scale;
		Draw(a_x, [=, text = std::string(a_text), size = _fontSize * a_scale](ui::Shapes& a_shapes, Vec2 a_at) {
			a_shapes.Text({ a_at.x, a_at.y + a_drop }, a_color, text, size);
		});
		Widen(right);
		return right;
	}

	float OverlayCanvas::TextRight(float a_right, std::string_view a_text, std::uint32_t a_color, float a_scale, float a_drop)
	{
		return Text(std::max(0.0f, a_right - TextWidth(a_text) * a_scale), a_text, a_color, a_scale, a_drop);
	}

	void OverlayCanvas::Place()
	{
		if (_blocks && _marks.empty())
			return;
		const auto id = std::format("lines-{}", _blocks);
		if (const ui::Layout block{ id, ui::kVertical, { ui::Units(_bottom / ui::Metrics().unit) } }; block) {
			block.Next();
			// Only a sliver: a canvas takes the clicks that drag the window.
			const auto area = ui::Canvas("origin", { .heightUnits = 0.01f });
			if (!_blocks)
				DrawBackground(area.min, area.Width());
			ui::Draw([&](ui::Shapes& a_shapes) {
				for (const auto& [at, mark] : _marks)
					mark(a_shapes, { area.min.x + at.x, area.min.y + at.y });
			});
			_end = area.min.y + _bottom;
		}
		if (_tooltip)
			ui::TooltipText(_tooltip);
		_marks.clear();
		_tooltip = nullptr;
		_top = _bottom = 0.0f;
		_started = _widgetsLast = false;
		++_blocks;
	}

	OverlayCanvas::Vec2 OverlayCanvas::Finish()
	{
		// An empty line finds where the widgets ended.
		if (_widgetsLast && _marks.empty())
			Draw(0.0f, [](ui::Shapes&, Vec2) {});
		Place();
		return { std::ceil(_width + _padding * 2.0f), std::ceil(_end - _windowTop + _paddingBottom) };
	}

	void DrawClassicHeading(OverlayCanvas& a_canvas, std::string_view a_label, std::string_view a_readout)
	{
		const float font = a_canvas.FontSize(), gap = font * 0.5f;
		const auto dim = DimTextColor();
		a_canvas.Line(font * 0.3f);
		a_canvas.Line();
		const float start = a_canvas.Text(0.0f, a_label, dim) + gap;
		float end = a_canvas.Width();
		if (!a_readout.empty()) {
			a_canvas.TextRight(end, a_readout, dim);
			end -= TextWidth(a_readout) + gap;
		}
		if (end <= start)
			return;
		a_canvas.Draw(start, [=, length = end - start](ui::Shapes& a_shapes, Vec2 a_from) {
			const float y = std::floor(a_from.y + font * 0.5f) + 0.5f;
			a_shapes.Line({ a_from.x, y }, { a_from.x + length, y }, RuleColor());
		});
	}

	void DrawClassicRates(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics, const Settings& a_settings)
	{
		constexpr float kNumberScale = 1.9f;
		const float font = a_canvas.FontSize(), width = a_canvas.Width();
		const auto theme = ui::Theme();
		const auto text = theme.text, dim = DimTextColor();
		const bool post = a_metrics.frameGeneration;
		const float multiplier = a_metrics.postMultiplier;

		// The unit and the frametime sit on the large number's baseline.
		const float drop = font * (kNumberScale * 0.88f - 1.0f);
		a_canvas.Line(font * kNumberScale);
		const float number = a_canvas.TextRight(TextWidth("000.0") * kNumberScale, std::format("{:.1f}", a_metrics.fps), text, kNumberScale);
		a_canvas.Text(number + font * 0.35f, post ? "Raw FPS" : "FPS", dim, 1.0f, drop);
		a_canvas.TextRight(width, std::format("{:.2f} ms", a_metrics.frameMs), text, 1.0f, drop);

		const auto stat = [&](float a_x, std::string_view a_label, std::string_view a_value) {
			return a_canvas.Text(a_canvas.Text(a_x, a_label, dim) + font * 0.3f, a_value, text);
		};
		a_canvas.Line();
		const float average = stat(0.0f, "Avg", NumberOrDash(FpsOf(a_metrics.averageMs), 1));
		stat(average + font, "1% Low", NumberOrDash(FpsOf(a_metrics.p99Ms), 1));
		a_canvas.Tooltip("Average and 1% low FPS over the last 5 seconds.");
		if (post) {
			a_canvas.Line();
			const float end = stat(0.0f, "Post-FG", std::format("{:.1f} FPS", a_metrics.fps * multiplier));
			a_canvas.Text(end + font * 0.3f, std::format("({:.2f} ms, {:.1f}x {})", a_metrics.frameMs / multiplier, multiplier, a_metrics.postMeasured ? "measured" : "calculated"), dim);
		}

		for (const auto& source : GraphSources(a_metrics, a_settings)) {
			a_canvas.Line(font * 0.2f);
			a_canvas.Line();
			a_canvas.Text(0.0f, !post ? "Frametime" : source.post ? "Post-FG frametime" :
																	"Pre-FG frametime",
				dim);
			if (a_metrics.slowestMs > 0.0f)
				a_canvas.TextRight(width, std::format("worst {:.1f} ms", a_metrics.slowestMs / (source.post ? multiplier : 1.0f)), dim);
			const auto line = source.post ? theme.info : theme.success;
			const Vec2 size{ width, font * 3.2f };
			a_canvas.Line(size.y);
			DrawGraph(a_canvas, 0.0f, size, source, source.maxMs,
				{ .line = line,
					.fill = Fade(line, 0.15f),
					.frame = BorderColor(),
					.thickness = std::max(1.0f, 1.25f * a_canvas.Scale()),
					.fpsGuides = true });
		}
	}

	void DrawClassicVRAM(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics)
	{
		if (!a_metrics.vramBudget) {
			DrawClassicHeading(a_canvas, "VRAM", "unavailable");
			return;
		}
		const auto vram = VRAMOf(a_metrics);
		DrawClassicHeading(a_canvas, "VRAM", VRAMReadout(vram));
		DrawUsageBar(a_canvas, std::max(3.0f, a_canvas.FontSize() * 0.3f), vram.fraction, VRAMColor(vram.fraction, ui::Theme().accent));
	}

	const char* StyleHint(OverlayStyle a_style)
	{
		return TraitsOf(a_style).hint;
	}

	void DrawStyle(OverlayCanvas& a_canvas, const OverlayMetrics& a_metrics, const Settings& a_settings)
	{
		const auto& traits = TraitsOf(a_settings.Style);
		if (traits.draw)
			traits.draw(a_canvas, a_metrics, a_settings, traits.palette());
	}
}
