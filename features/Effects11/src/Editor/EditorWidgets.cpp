#include "EditorWidgets.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <iterator>
#include <span>

namespace ui = cs::ui;

namespace Effects11UI
{
	namespace
	{
		// Ranges up to this width get a slider; wider ranges (e.g. 0..30000 intensities) get a drag
		// field, where a slider would move hundreds of units per pixel.
		constexpr float kSliderMaxRange = 10.0f;
		constexpr int kSliderMaxIntRange = 100;

		bool IsLower(char c) { return std::islower(static_cast<unsigned char>(c)) != 0; }
		bool IsUpper(char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; }
		bool IsDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

		bool IsJoiningWord(std::string_view a_word)
		{
			static constexpr std::string_view words[] = { "Of", "From", "To", "And", "In", "On", "At", "For", "By" };
			return std::find(std::begin(words), std::end(words), a_word) != std::end(words);
		}

		struct ClipboardState
		{
			enum class Kind
			{
				None,
				Float,
				Color
			} kind = Kind::None;
			float values[Clipboard::kColorComponents] = {};
		} clipboard;
	}

	std::string PrettifyName(std::string_view a_key)
	{
		std::string words;
		words.reserve(a_key.size() + 8);

		for (size_t i = 0; i < a_key.size(); ++i) {
			const char c = a_key[i];
			if (c == '_') {
				if (!words.empty() && words.back() != ' ')
					words += ' ';
				continue;
			}
			if (i > 0 && !words.empty() && words.back() != ' ') {
				const char prev = a_key[i - 1];
				const char next = i + 1 < a_key.size() ? a_key[i + 1] : '\0';
				const bool lowerToUpper = IsUpper(c) && (IsLower(prev) || IsDigit(prev));
				const bool acronymEnd = IsUpper(c) && IsUpper(prev) && IsLower(next);
				const bool letterToDigit = IsDigit(c) && !IsDigit(prev);
				if (lowerToUpper || acronymEnd || letterToDigit)
					words += ' ';
			}
			words += c;
		}

		// Lowercase joining words after the first ("Depth Of Field" -> "Depth of Field")
		std::string result;
		result.reserve(words.size());
		size_t start = 0;
		bool first = true;
		while (start < words.size()) {
			size_t end = words.find(' ', start);
			if (end == std::string::npos)
				end = words.size();
			std::string word = words.substr(start, end - start);
			if (!first && IsJoiningWord(word))
				word[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(word[0])));
			if (!result.empty())
				result += ' ';
			result += word;
			first = false;
			start = end + 1;
		}
		return result;
	}

	bool ContainsNoCase(std::string_view a_text, std::string_view a_filter)
	{
		if (a_filter.empty())
			return true;
		auto it = std::search(a_text.begin(), a_text.end(), a_filter.begin(), a_filter.end(), [](char a, char b) {
			return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
		});
		return it != a_text.end();
	}

	int DecimalsForStep(float a_step)
	{
		if (!(a_step > 0.0f))
			return 3;
		const int decimals = static_cast<int>(std::ceil(-std::log10(a_step) - 1e-4f));
		return std::clamp(decimals, 0, 4);
	}

	std::string MakeFormat(int a_decimals, std::string_view a_prefix)
	{
		std::string format;
		// '%' in a (translated) prefix would be read as a conversion
		for (char c : a_prefix) {
			if (c == '%')
				format += '%';
			format += c;
		}
		if (!a_prefix.empty())
			format += "  ";
		format += "%." + std::to_string(std::clamp(a_decimals, 0, 6)) + "f";
		return format;
	}

	// The host keeps a popup open until the user clicks away. Key it to the
	// actual variable and period so filtering or reordering cannot move an edit.
	bool& PopupState(const void* a_parameter, int a_period, bool a_clicked)
	{
		static thread_local const void* parameter = nullptr;
		static thread_local int period = -1;
		static thread_local bool open = false;
		static thread_local bool closed = false;
		if (a_clicked) {
			parameter = a_parameter;
			period = a_period;
			open = true;
		}
		closed = false;
		return parameter == a_parameter && period == a_period ? open : closed;
	}

	PropertyRow::PropertyRow(const char* a_label, bool a_dimmed)
	{
		cells.Next();
		ui::Text(a_label, { .tone = a_dimmed ? ui::Tone::kMuted : ui::Tone::kInherit, .wrap = true });
	}

	bool& PropertyRow::Actions(const void* a_parameter, int a_period) const
	{
		cells.Next();
		return PopupState(a_parameter, a_period, ui::Button({ .label = "...", .id = "actions", .tooltip = "Reset, copy or paste", .style = ui::ButtonStyle::kSubtle }));
	}

	void WindowTitle(const char* a_title, bool& a_open)
	{
		const ui::Layout row{ "title", { ui::Fill(), ui::Fit() } };
		row.Next();
		ui::Text(a_title, { .tone = ui::Tone::kAccent });
		row.Next();
		if (ui::Button({ .label = "Close", .style = ui::ButtonStyle::kSubtle }))
			a_open = false;
		ui::Separator();
	}

	bool FloatValue(const char* a_id, float* a_value, float a_min, float a_max, float a_step, const char* a_format)
	{
		const float range = a_max - a_min;
		const bool slider = range > 0.0f && range <= kSliderMaxRange;
		const float speed = a_step > 0.0f ? a_step : (std::max)(range / 1000.0f, 0.001f);
		return ui::Numeric(a_id, *a_value, { .min = a_min, .max = a_max, .format = a_format, .style = slider ? ui::NumericStyle::kSlider : ui::NumericStyle::kDrag, .clamp = true, .dragSpeed = speed }).changed;
	}

	bool FloatNValue(const char* a_id, float* a_values, int a_components, float a_min, float a_max, const char* a_format)
	{
		const auto edit = [&]<std::size_t N>() {
			std::array<float, N> values{};
			std::copy_n(a_values, N, values.begin());
			if (!ui::Vector(a_id, values, { .min = a_min, .max = a_max, .format = a_format, .clamp = true }))
				return false;
			std::ranges::copy(values, a_values);
			return true;
		};
		if (a_components == 2)
			return edit.operator()<2>();
		if (a_components == 3)
			return edit.operator()<3>();
		return edit.operator()<4>();
	}

	bool IntValue(const char* a_id, int* a_value, int a_min, int a_max)
	{
		const bool slider = a_max > a_min && static_cast<std::int64_t>(a_max) - a_min <= kSliderMaxIntRange;
		return ui::Numeric(a_id, *a_value, { .min = a_min, .max = a_max, .format = "%d", .style = slider ? ui::NumericStyle::kSlider : ui::NumericStyle::kDrag, .clamp = true, .dragSpeed = 1.0f }).changed;
	}

	ui::CanvasArea Swatch(const float* a_color, float a_alpha, float a_weight)
	{
		const auto box = ui::Canvas("sample", { .heightUnits = 1.5f, .focusable = true });
		const auto color = cs::ui::Pack({ a_color[0], a_color[1], a_color[2], a_alpha });
		ui::Draw([&](ui::Shapes& a_shapes) {
			a_shapes.RectFilled(box.min, box.max, color, 2.f);
			if (a_weight > 0.f)
				a_shapes.RectFilled(box.At(0.f, .9f), box.At(std::min(a_weight, 1.f), 1.f), 0xFFFFFFFF);
		});
		return box;
	}

	bool ColorValue(const char* a_id, float* a_color, int a_components, bool a_hdr)
	{
		// A packed colour picker would quantise shader values and clip HDR highlights.
		const ui::Id id{ a_id };
		constexpr const char* formats[] = { "R %.3f", "G %.3f", "B %.3f", "A %.3f" };
		const int components = a_components >= 4 ? 4 : 3;
		const std::array widths{ ui::Units(1.5f), ui::Fill(), ui::Fill(), ui::Fill(), ui::Fill() };
		const ui::Layout fields{ "channels", std::span{ widths }.first(components + 1) };
		fields.Next();
		Swatch(a_color, components == 4 ? a_color[3] : 1.f);
		bool changed = false;
		for (int i = 0; i < components; ++i) {
			fields.Next();
			const ui::Id channel{ i };
			ui::NumericOptions<float> options{ .min = 0.f, .format = formats[i], .style = ui::NumericStyle::kDrag, .clamp = true, .dragSpeed = .005f };
			if (!a_hdr || i == 3)
				options.max = 1.f;
			changed |= ui::Numeric("value", a_color[i], options).changed;
		}
		return changed;
	}

	namespace Clipboard
	{
		void SetFloat(float a_value)
		{
			clipboard.kind = ClipboardState::Kind::Float;
			clipboard.values[0] = a_value;
			dmui::ui::SetClipboardText(std::format("{:.4f}", a_value));
		}

		void SetColor(const float* a_rgb)
		{
			clipboard.kind = ClipboardState::Kind::Color;
			std::copy_n(a_rgb, kColorComponents, clipboard.values);
			dmui::ui::SetClipboardText(std::format("{:.4f}, {:.4f}, {:.4f}", a_rgb[0], a_rgb[1], a_rgb[2]));
		}

		bool HasFloat() { return clipboard.kind == ClipboardState::Kind::Float; }
		bool HasColor() { return clipboard.kind == ClipboardState::Kind::Color; }
		float GetFloat() { return clipboard.values[0]; }
		void GetColor(float* a_rgb) { std::copy_n(clipboard.values, kColorComponents, a_rgb); }
	}
}
