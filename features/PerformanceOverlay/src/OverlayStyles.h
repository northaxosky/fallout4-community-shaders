#pragma once

#include "Menu/UI.h"
#include "PerformanceOverlaySettings.h"

#include <Features/PerformanceOverlay/CircularBuffer.h>

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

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

	// Lays out and measures the overlay's lines; colors are 0xRRGGBBAA.
	class OverlayCanvas
	{
	public:
		using Vec2 = ui::Vec2;
		// Draws from a screen position.
		using Mark = std::function<void(ui::Shapes&, Vec2)>;

		OverlayCanvas(const Settings& a_settings, Vec2 a_windowSize);

		float FontSize() const noexcept { return _fontSize; }
		float Scale() const noexcept { return _scale; }
		float Width() const noexcept { return _width; }
		void Widen(float a_width) noexcept;

		// Starts the next line; the height defaults to one line of text.
		void Line(float a_height) noexcept;
		void Line() noexcept { Line(_fontSize); }
		// A mark a_x from the left edge of the current line, at its top.
		void Draw(float a_x, Mark a_mark);
		// Text on the current line, a_drop below its top; returns the right edge.
		float Text(float a_x, std::string_view a_text, std::uint32_t a_color, float a_scale = 1.0f, float a_drop = 0.0f);
		float TextRight(float a_right, std::string_view a_text, std::uint32_t a_color, float a_scale = 1.0f, float a_drop = 0.0f);
		// Help for the lines since the last widgets.
		void Tooltip(const char* a_text) noexcept { _tooltip = a_text; }

		// Runs regular widgets below the lines; a_draw returns whether it drew.
		template <class Draw>
		bool Widgets(Draw&& a_draw)
		{
			Place();
			const bool drew = a_draw();
			_widgetsLast |= drew;
			return drew;
		}

		// Places what is left and returns the window size that fits everything.
		Vec2 Finish();

	private:
		struct Placed
		{
			Vec2 at;
			Mark mark;
		};

		// Reserves room for the lines so far and draws them.
		void Place();
		void DrawBackground(Vec2 a_origin, float a_contentWidth);

		const Settings& _settings;
		Vec2 _window{};
		float _padding{}, _paddingBottom{};
		float _fontSize{}, _scale{}, _spacing{};
		// Within the block of lines being laid out.
		std::vector<Placed> _marks;
		const char* _tooltip{};
		float _top{}, _bottom{}, _width{};
		bool _started{}, _widgetsLast{};
		int _blocks{};
		// Screen positions of the window's top and the content's end.
		float _windowTop{}, _end{};
	};

	void DrawClassicRates(OverlayCanvas&, const OverlayMetrics&, const Settings&);
	void DrawClassicVRAM(OverlayCanvas&, const OverlayMetrics&);
	// A dim label, a hairline, and an optional readout at the right edge.
	void DrawClassicHeading(OverlayCanvas&, std::string_view a_label, std::string_view a_readout = {});
	const char* StyleHint(OverlayStyle);
	// Every style except Classic, whose sections the feature arranges.
	void DrawStyle(OverlayCanvas&, const OverlayMetrics&, const Settings&);
}
