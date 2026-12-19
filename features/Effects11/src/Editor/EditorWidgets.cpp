#include "EditorWidgets.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <format>
#include <iterator>

#include "Utils/UI.h"

namespace Effects11UI
{
	namespace
	{
		// Ranges up to this width get a slider; wider ranges (e.g. 0..30000 intensities) get a drag
		// field, where a slider would move hundreds of units per pixel.
		constexpr float kSliderMaxRange = 10.0f;
		constexpr int kSliderMaxIntRange = 100;
		constexpr float kLabelColumnWeight = 0.44f;
		constexpr float kValueColumnWeight = 0.56f;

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

	bool BeginPropertyTable(const char* a_id)
	{
		constexpr dmui::ui::TableFlags flags = dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kRowBg | dmui::ui::TableFlags::kPadOuterX;
		if (!dmui::ui::BeginTable(a_id, 2, flags))
			return false;
		dmui::ui::TableSetupColumn("##label", dmui::ui::TableColumnFlags::kWidthStretch, kLabelColumnWeight);
		dmui::ui::TableSetupColumn("##value", dmui::ui::TableColumnFlags::kWidthStretch, kValueColumnWeight);
		return true;
	}

	void EndPropertyTable()
	{
		dmui::ui::EndTable();
	}

	bool PropertyLabel(const char* a_label, bool a_dimmed, const LabelBadge& a_badge)
	{
		dmui::ui::TableNextRow();
		static_cast<void>(dmui::ui::TableSetColumnIndex(0));
		AlignTextToFramePadding();
		if (a_dimmed)
			Util::TextUnformattedDisabled(a_label);
		else
			dmui::ui::TextUnformatted(a_label);
		const bool hovered = dmui::ui::IsItemHovered(dmui::ui::HoveredFlags::kAllowWhenDisabled);
		if (a_badge.text)
			Badge(a_badge.text, a_badge.color, a_badge.tooltip);
		static_cast<void>(dmui::ui::TableSetColumnIndex(1));
		dmui::ui::SetNextItemWidth(-FLT_MIN);
		return hovered;
	}

	void PropertyContinuation()
	{
		dmui::ui::TableNextRow();
		static_cast<void>(dmui::ui::TableSetColumnIndex(1));
		dmui::ui::SetNextItemWidth(-FLT_MIN);
	}

	void AlignTextToFramePadding()
	{
		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		dmui::ui::SetCursorPosY(dmui::ui::GetCursorPosY() + metrics.framePadding.y);
	}

	void ContextButton(const char* a_popupId)
	{
		if (dmui::ui::Button("...##contextButton"))
			dmui::ui::OpenPopup(a_popupId);
		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		dmui::ui::SameLine(0.0f, metrics.itemInnerSpacing.x);
		dmui::ui::SetNextItemWidth(-FLT_MIN);
	}

	bool BeginWindowPanel(const char* a_id, const char* a_title, bool* a_open, const dmui::ui::Vec2& a_size)
	{
		if (!dmui::ui::BeginPanel(a_id, a_size))
			return false;
		dmui::ui::TextUnformatted(a_title);
		if (a_open) {
			const float size = dmui::ui::GetFrameHeight();
			dmui::ui::SameLine();
			if (const float slack = dmui::ui::GetContentRegionAvail().x - size; slack > 0.0f)
				dmui::ui::SetCursorPosX(dmui::ui::GetCursorPosX() + slack);
			if (dmui::ui::Button("X##closePanel", { size, size }))
				*a_open = false;
		}
		dmui::ui::Separator();
		return true;
	}

	void EndWindowPanel()
	{
		dmui::ui::EndPanel();
	}

	bool FloatValue(const char* a_id, float* a_value, float a_min, float a_max, float a_step, const char* a_format)
	{
		constexpr dmui::ui::SliderFlags flags = dmui::ui::SliderFlags::kAlwaysClamp;
		const float range = a_max - a_min;
		if (range > 0.0f && range <= kSliderMaxRange)
			return dmui::ui::SliderScalar(a_id, a_value, &a_min, &a_max, a_format, flags);
		const float speed = a_step > 0.0f ? a_step : (std::max)(range / 1000.0f, 0.001f);
		return dmui::ui::DragScalar(a_id, a_value, speed, &a_min, &a_max, a_format, flags);
	}

	bool FloatNValue(const char* a_id, float* a_values, int a_components, float a_min, float a_max, const char* a_format)
	{
		constexpr dmui::ui::SliderFlags flags = dmui::ui::SliderFlags::kAlwaysClamp;
		const int components = std::clamp(a_components, 2, 4);
		const float range = a_max - a_min;
		const bool slider = range > 0.0f && range <= kSliderMaxRange;
		const float speed = (std::max)(range / 1000.0f, 0.001f);

		// FO4: DearModdingUI has no SliderScalarN or DragScalarN, so the components are scalars sharing the line.
		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		const float spacing = metrics.itemInnerSpacing.x;
		const float width = (std::max)((dmui::ui::GetContentRegionAvail().x - spacing * static_cast<float>(components - 1)) / static_cast<float>(components), 1.0f);
		bool changed = false;
		dmui::ui::PushID(a_id);
		for (int i = 0; i < components; ++i) {
			if (i > 0)
				dmui::ui::SameLine(0.0f, spacing);
			dmui::ui::PushID(i);
			dmui::ui::SetNextItemWidth(width);
			if (slider)
				changed |= dmui::ui::SliderScalar("##c", &a_values[i], &a_min, &a_max, a_format, flags);
			else
				changed |= dmui::ui::DragScalar("##c", &a_values[i], speed, &a_min, &a_max, a_format, flags);
			dmui::ui::PopID();
		}
		dmui::ui::PopID();
		return changed;
	}

	bool IntValue(const char* a_id, int* a_value, int a_min, int a_max)
	{
		constexpr dmui::ui::SliderFlags flags = dmui::ui::SliderFlags::kAlwaysClamp;
		if (a_max > a_min && a_max - a_min <= kSliderMaxIntRange)
			return dmui::ui::SliderScalar(a_id, a_value, &a_min, &a_max, "%d", flags);
		return dmui::ui::DragScalar(a_id, a_value, 1.0f, &a_min, &a_max, "%d", flags);
	}

	bool ColorValue(const char* a_id, float* a_color, int a_components, bool a_hdr)
	{
		// FO4: DearModdingUI has no ColorEdit3, ColorEdit4 or picker, so a swatch is followed by one drag field per
		// channel. HDR channels have no upper bound; alpha stays within 0 to 1.
		constexpr const char* formats[] = { "R %.3f", "G %.3f", "B %.3f", "A %.3f" };
		constexpr float kChannelSpeed = 0.005f;
		const int components = a_components >= 4 ? 4 : 3;
		const float min = 0.0f;
		const float max = 1.0f;

		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		const float spacing = metrics.itemInnerSpacing.x;
		const float swatch = dmui::ui::GetFrameHeight();
		const float width = (std::max)((dmui::ui::GetContentRegionAvail().x - swatch - spacing * static_cast<float>(components)) / static_cast<float>(components), 1.0f);

		const dmui::ui::Vec2 swatchMin = dmui::ui::GetCursorScreenPos();
		dmui::ui::Dummy({ swatch, swatch });
		dmui::ui::WindowDrawList().AddRectFilled(swatchMin, { swatchMin.x + swatch, swatchMin.y + swatch },
			dmui::ui::GetColorU32(dmui::ui::Vec4{ a_color[0], a_color[1], a_color[2], 1.0f }), metrics.frameRounding);

		bool changed = false;
		dmui::ui::PushID(a_id);
		for (int i = 0; i < components; ++i) {
			dmui::ui::SameLine(0.0f, spacing);
			dmui::ui::PushID(i);
			dmui::ui::SetNextItemWidth(width);
			const bool bounded = !a_hdr || i == 3;
			changed |= dmui::ui::DragScalar("##c", &a_color[i], kChannelSpeed, &min, bounded ? &max : nullptr, formats[i], dmui::ui::SliderFlags::kAlwaysClamp);
			dmui::ui::PopID();
		}
		dmui::ui::PopID();
		return changed;
	}

	void Badge(const char* a_text, const dmui::ui::Vec4& a_color, const char* a_tooltip)
	{
		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		dmui::ui::SameLine(0.0f, metrics.itemInnerSpacing.x);
		dmui::ui::TextColored(a_color, "%s", a_text);
		if (a_tooltip)
			Util::AddTooltip(a_tooltip, dmui::ui::HoveredFlags::kNone);
	}

	void HeaderTags(const dmui::ui::Vec2& a_itemMin, const dmui::ui::Vec2& a_itemMax, std::initializer_list<std::pair<const char*, dmui::ui::Vec4>> a_tags, float a_rightInset)
	{
		DMUI_StyleMetrics metrics{};
		static_cast<void>(dmui::ui::GetStyleMetrics(metrics));
		const float spacing = metrics.itemSpacing.x;
		// FO4: DearModdingUI has no GetTextLineHeight; a text line is one font size tall.
		const float y = a_itemMin.y + (a_itemMax.y - a_itemMin.y - dmui::ui::GetFontSize()) * 0.5f;
		float x = a_itemMax.x - metrics.framePadding.x - a_rightInset;

		const auto drawList = dmui::ui::WindowDrawList();
		for (auto it = std::rbegin(a_tags); it != std::rend(a_tags); ++it) {
			const auto& [text, color] = *it;
			if (!text || !*text)
				continue;
			x -= dmui::ui::CalcTextSize(text).x;
			drawList.AddText(dmui::ui::Vec2{ x, y }, dmui::ui::GetColorU32(color), text);
			x -= spacing;
		}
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
