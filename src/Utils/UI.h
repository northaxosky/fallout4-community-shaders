#pragma once

#include "Host/HostClient.h"

#include <DearModdingUI/FontMetrics.h>
#include <DearModdingUI/UI.h>
#include <DearModdingUI/UI/Colors.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace Util
{
	// FO4: DmUI has no UI scale query; font size over its baseline is the scale.
	inline float GetUIScale()
	{
		return dmui::ui::GetFontSize() / DearModdingUI::Theme::kBaselineFontSize;
	}

	/**
	 * Usage:
	 * {
	 *      auto _ = DisableGuard(disableThis);
	 *      ... Some settings ...
	 * }
	*/
	class DisableGuard
	{
	private:
		bool disable;

	public:
		DisableGuard(bool disable) :
			disable(disable)
		{
			if (disable)
				dmui::ui::BeginDisabled();
		}
		~DisableGuard()
		{
			if (disable)
				dmui::ui::EndDisabled();
		}
	};

	/**
	 * Renders text using the disabled text color.
	 * @param a_text Start of the text
	 * @param a_textEnd Optional end pointer (nullptr for null-terminated strings)
	 */
	inline void TextUnformattedDisabled(const char* a_text, const char* a_textEnd = nullptr)
	{
		dmui::ui::PushStyleColor(dmui::ui::Color::kText, dmui::ui::GetStyleColor(dmui::ui::Color::kTextDisabled));
		dmui::ui::TextUnformatted(a_text, a_textEnd);
		dmui::ui::PopStyleColor();
	}

	/** @brief Hover flags that still show tooltips on greyed controls, which must explain why they are greyed. */
	inline constexpr dmui::ui::HoveredFlags kTooltipWhenDisabled =
		dmui::ui::HoveredFlags::kDelayNormal | dmui::ui::HoveredFlags::kAllowWhenDisabled;

	/**
	 * Shows a tooltip with wrapped text when the previous item is hovered.
	 * @param a_desc Tooltip text
	 * @param a_flags Hover flags (default: HoveredFlags::kDelayNormal)
	 */
	// FO4: the DearModdingUI host places tooltips itself, so there is no SetTooltipPositionNearMouse.
	inline void AddTooltip(const char* a_desc, dmui::ui::HoveredFlags a_flags = dmui::ui::HoveredFlags::kDelayNormal)
	{
		if (dmui::ui::IsItemHovered(a_flags)) {
			dmui::ui::PushStyleVar(dmui::ui::StyleVar::kWindowPadding, dmui::ui::Vec2{ 8, 8 });
			if (dmui::ui::BeginTooltip()) {
				dmui::ui::PushTextWrapPos(dmui::ui::GetFontSize() * 50.0f);
				dmui::ui::TextUnformatted(a_desc);
				dmui::ui::PopTextWrapPos();
				dmui::ui::EndTooltip();
			}
			dmui::ui::PopStyleVar();
		}
	}

	/**
	 * Provides access to theme-aware UI colors for consistent styling.
	 */
	// FO4: F4CS has no theme of its own; the status colours are the DearModdingUI host theme's.
	namespace Colors
	{
		inline dmui::ui::Vec4 GetSuccess() { return dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusSuccess); }
		inline dmui::ui::Vec4 GetWarning() { return dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusWarning); }
		inline dmui::ui::Vec4 GetError() { return dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError); }
		inline dmui::ui::Vec4 GetInfo() { return dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusInfo); }
		inline dmui::ui::Vec4 GetDisabled() { return dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusDisable); }
	}

	/** Theme-colored text rendering — self-contained push/text/pop per call. */
	namespace Text
	{
		// FO4: DearModdingUI has no va_list text calls, so the text is formatted here first.
		inline std::string FormatV(const char* fmt, va_list args)
		{
			va_list measure;
			va_copy(measure, args);
			const int length = std::vsnprintf(nullptr, 0, fmt, measure);
			va_end(measure);
			if (length <= 0)
				return {};
			std::string text(static_cast<size_t>(length), '\0');
			std::vsnprintf(text.data(), text.size() + 1, fmt, args);
			return text;
		}

		inline void ColoredTextV(dmui::ui::Vec4 color, const char* fmt, va_list args)
		{
			dmui::ui::PushStyleColor(dmui::ui::Color::kText, color);
			dmui::ui::TextUnformatted(FormatV(fmt, args));
			dmui::ui::PopStyleColor();
		}

		inline void ColoredTextWrappedV(dmui::ui::Vec4 color, const char* fmt, va_list args)
		{
			dmui::ui::PushStyleColor(dmui::ui::Color::kText, color);
			dmui::ui::TextWrapped("%s", FormatV(fmt, args).c_str());
			dmui::ui::PopStyleColor();
		}

#define UTIL_TEXT(Name, ColorFn)                    \
	inline void Name(const char* fmt, ...)          \
	{                                               \
		va_list args;                               \
		va_start(args, fmt);                        \
		ColoredTextV(Colors::ColorFn(), fmt, args); \
		va_end(args);                               \
	}
#define UTIL_TEXT_WRAPPED(Name, ColorFn)                   \
	inline void Name(const char* fmt, ...)                 \
	{                                                      \
		va_list args;                                      \
		va_start(args, fmt);                               \
		ColoredTextWrappedV(Colors::ColorFn(), fmt, args); \
		va_end(args);                                      \
	}

		UTIL_TEXT(Warning, GetWarning)
		UTIL_TEXT_WRAPPED(WrappedWarning, GetWarning)
		UTIL_TEXT(Error, GetError)
		UTIL_TEXT_WRAPPED(WrappedError, GetError)
		UTIL_TEXT(Success, GetSuccess)
		UTIL_TEXT(Info, GetInfo)
		UTIL_TEXT_WRAPPED(WrappedInfo, GetInfo)

#undef UTIL_TEXT
#undef UTIL_TEXT_WRAPPED
	}

	/** @brief When locked, draws a lock message and greys every control until the scope ends. */
	// FO4: DearModdingUI has no status banner; the message is wrapped warning text and is not clickable.
	class LockedSection
	{
	public:
		LockedSection(bool a_locked, const char* a_message) :
			m_locked(a_locked)
		{
			if (!m_locked)
				return;
			Text::WrappedWarning("%s", a_message);
			dmui::ui::Spacing();
			dmui::ui::BeginDisabled();
		}
		~LockedSection()
		{
			if (m_locked)
				dmui::ui::EndDisabled();
		}

		LockedSection(const LockedSection&) = delete;
		LockedSection& operator=(const LockedSection&) = delete;

	private:
		bool m_locked;
	};

	/** @brief Drop-in for the DearModdingUI button. */
	// FO4: the host draws and animates its own buttons, so there is no eased hover blend or cursor shape here.
	inline bool Button(const char* label, const dmui::ui::Vec2& size = dmui::ui::Vec2{ 0, 0 })
	{
		return dmui::ui::Button(label, size);
	}

	/**
	 * RAII wrapper for styled buttons that automatically applies and restores styling.
	 * Use this to ensure consistent button styling without forgetting to pop styles.
	 */
	class StyledButtonWrapper
	{
	public:
		/**
		 * Creates a styled button wrapper with custom colors.
		 * @param normalColor Color when button is not hovered/pressed
		 * @param hoveredColor Color when button is hovered
		 * @param activeColor Color when button is pressed
		 */
		StyledButtonWrapper(const dmui::ui::Vec4& normalColor, const dmui::ui::Vec4& hoveredColor, const dmui::ui::Vec4& activeColor)
		{
			dmui::ui::PushStyleColor(dmui::ui::Color::kButton, normalColor);
			dmui::ui::PushStyleColor(dmui::ui::Color::kButtonHovered, hoveredColor);
			dmui::ui::PushStyleColor(dmui::ui::Color::kButtonActive, activeColor);
		}

		/**
		 * Destructor automatically pops the applied styles
		 */
		~StyledButtonWrapper()
		{
			dmui::ui::PopStyleColor(3);
		}

		// Delete copy and move operations to prevent double pops
		StyledButtonWrapper(const StyledButtonWrapper&) = delete;
		StyledButtonWrapper& operator=(const StyledButtonWrapper&) = delete;
		StyledButtonWrapper(StyledButtonWrapper&&) = delete;
		StyledButtonWrapper& operator=(StyledButtonWrapper&&) = delete;
	};

	// FO4: the alphas are Skyrim's ThemeManager constants BUTTON_STATUS_TEXT_HOVER_ALPHA and BUTTON_STATUS_TEXT_ACTIVE_ALPHA; F4CS has no ThemeManager.
	inline StyledButtonWrapper StatusTextButtonStyle(const dmui::ui::Vec4& color)
	{
		return StyledButtonWrapper(color,
			dmui::ui::Vec4{ color.x, color.y, color.z, 0.8f },
			dmui::ui::Vec4{ color.x, color.y, color.z, 1.0f });
	}

	/** Style for confirmatory or positive actions such as Apply, Confirm, or Accept. */
	inline StyledButtonWrapper SuccessButtonStyle()
	{
		return StatusTextButtonStyle(Colors::GetSuccess());
	}

	/** Style for cautionary or reversible actions such as Revert, Undo, or Reset to saved values. */
	inline StyledButtonWrapper WarningButtonStyle()
	{
		return StatusTextButtonStyle(Colors::GetWarning());
	}

	/** Draws a theme success-colored button for confirmatory or positive actions. */
	inline bool SuccessButton(const char* label, const dmui::ui::Vec2& size = dmui::ui::Vec2{ 0, 0 })
	{
		auto _style = SuccessButtonStyle();
		return Util::Button(label, size);
	}

	/** Draws a theme warning-colored button for cautionary or reversible actions. */
	inline bool WarningButton(const char* label, const dmui::ui::Vec2& size = dmui::ui::Vec2{ 0, 0 })
	{
		auto _style = WarningButtonStyle();
		return Util::Button(label, size);
	}

	/** @brief DearModdingUI Selectable, for call sites that prefer the Util namespace. */
	inline bool Selectable(const char* label, bool selected = false, dmui::ui::SelectableFlags flags = dmui::ui::SelectableFlags::kNone, const dmui::ui::Vec2& size = dmui::ui::Vec2{ 0, 0 })
	{
		return dmui::ui::Selectable(label, selected, flags, size);
	}
	/** @brief Selectable() overload that toggles `*selected` when clicked. */
	inline bool Selectable(const char* label, bool* selected, dmui::ui::SelectableFlags flags = dmui::ui::SelectableFlags::kNone, const dmui::ui::Vec2& size = dmui::ui::Vec2{ 0, 0 })
	{
		return dmui::ui::Selectable(label, selected, flags, size);
	}

	/**
	 * @brief Search input with a magnifier inside the frame and a clear button while it holds text.
	 * @return True when the text changed this frame.
	 */
	// FO4: the host draws its own search input and owns its Escape handling; it takes no Ctrl+F focus, input flags or callback.
	inline bool SearchField(const char* id, std::string& text, const char* hint, float width)
	{
		dmui::ui::SetNextItemWidth(width);
		return cs::host::HostClient::Get().Client().DrawSearchInput(id, hint, text).value_or(false);
	}

	/** @brief Row comparator for one column of a sortable table: (a, b, ascending) -> a before b. */
	template <typename T>
	using TableRowSortFunc = std::function<bool(const T&, const T&, bool)>;

	/** @brief The column a sortable table is sorted by and the direction. column -1 = leave the rows as they are. */
	struct TableSortSpec
	{
		int column = -1;
		bool ascending = true;
	};

	/**
	 * @brief Reads the current table's sort specs (between BeginTable and EndTable).
	 * Falls back to the defaults when the table has no active sort: a table that is not
	 * sortable, or a tristate one the user has un-sorted. Pass -1 to leave the rows as they are then.
	 */
	inline TableSortSpec ReadTableSortSpec(int defaultColumn = -1, bool defaultAscending = true)
	{
		TableSortSpec spec{ defaultColumn, defaultAscending };
		if (const auto sortSpecs = dmui::ui::TableGetSortSpecs(); !sortSpecs.empty()) {
			spec.column = sortSpecs.front().column;
			spec.ascending = sortSpecs.front().direction == DMUI_UI_SORT_DIRECTION_ASCENDING;
		}
		return spec;
	}

	/** @brief Stable-sorts rows with one comparator, unless the spec says to leave them as they are. */
	template <typename T>
	void SortTableRowsWith(std::vector<T>& rows, const TableSortSpec& spec, const TableRowSortFunc<T>& comparator)
	{
		if (spec.column < 0 || !comparator)
			return;
		const bool ascending = spec.ascending;
		std::stable_sort(rows.begin(), rows.end(), [&comparator, ascending](const T& a, const T& b) {
			return comparator(a, b, ascending);
		});
	}

	/** @brief Stable-sorts rows by the spec's column with that column's comparator; a column without one leaves the rows as they are. */
	template <typename T>
	void SortTableRows(std::vector<T>& rows, const TableSortSpec& spec, const std::vector<TableRowSortFunc<T>>& customSorts)
	{
		if (spec.column < 0 || static_cast<size_t>(spec.column) >= customSorts.size())
			return;
		SortTableRowsWith(rows, spec, customSorts[spec.column]);
	}
}
