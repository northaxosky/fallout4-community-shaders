#pragma once

#include "PerformanceOverlaySettings.h"

#include <DearModdingUI/UI.h>
#include <Features/PerformanceOverlay/CircularBuffer.h>

#include <cstdint>
#include <string_view>

namespace cs::features::performance_overlay
{
	// Everything a style shows; window figures read 0 while they warm up.
	struct OverlayMetrics
	{
		float fps{}, frameMs{};
		float averageMs{}, p99Ms{}, fastestMs{}, slowestMs{};
		float graphMaxMs{};
		bool frameGeneration{}, postMeasured{};
		// Presented frames per real frame; 1 without frame generation.
		float postMultiplier = 1.0f;
		std::uint64_t vramUsed{}, vramBudget{};
		float drawCalls{};
		const CircularBuffer<float>& history;
		const CircularBuffer<float>& postHistory;
	};

	// Draws lines of text and marks into the overlay window and measures them.
	class OverlayCanvas
	{
	public:
		using Vec2 = dmui::ui::Vec2;
		using Vec4 = dmui::ui::Vec4;

		OverlayCanvas(const Settings& a_settings, Vec2 a_windowSize);

		float FontSize() const noexcept { return _fontSize; }
		float Scale() const noexcept { return _scale; }
		float Width() const noexcept { return _width; }
		void Widen(float a_width) noexcept;

		// Starts the next line; the height defaults to one line of text.
		void Line(float a_height) noexcept;
		void Line() noexcept { Line(_fontSize); }
		// Screen position on the current line, from the content's left edge.
		Vec2 At(float a_x) const noexcept { return { _origin.x + a_x, _top }; }
		// Text on the current line, a_drop below its top; returns the right edge.
		float Text(float a_x, std::string_view a_text, Vec4 a_color, float a_scale = 1.0f, float a_drop = 0.0f);
		float TextRight(float a_right, std::string_view a_text, Vec4 a_color, float a_scale = 1.0f, float a_drop = 0.0f);
		// Help shown while the current line is hovered.
		void LineTooltip(const char* a_text) const;

		// Runs regular widgets below the lines; returns whether they drew.
		template <class Draw>
		bool Widgets(Draw&& a_draw)
		{
			BeginWidgets();
			a_draw();
			return EndWidgets();
		}

		// The window size that fits everything drawn.
		Vec2 Finish() const noexcept;

	private:
		void BeginWidgets() const;
		bool EndWidgets() noexcept;

		Vec2 _window{}, _origin{};
		float _padX{}, _padBottom{};
		float _fontSize{}, _scale{}, _spacing{};
		float _top{}, _bottom{}, _width{};
		bool _started{};
	};

	void DrawClassicRates(OverlayCanvas&, const OverlayMetrics&, const Settings&);
	void DrawClassicVRAM(OverlayCanvas&, const OverlayMetrics&);
	// A dim label, a hairline, and an optional readout at the right edge.
	void DrawClassicHeading(OverlayCanvas&, std::string_view a_label, std::string_view a_readout = {});
	const char* StyleHint(OverlayStyle);
	// Every style except Classic, whose sections the feature arranges.
	void DrawStyle(OverlayCanvas&, const OverlayMetrics&, const Settings&);
}
