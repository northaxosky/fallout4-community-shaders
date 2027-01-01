#pragma once

#include "Menu/UI.h"
#include <string>
#include <string_view>

/**
 * @brief Shared building blocks for the Effects 11 editor windows.
 *
 * Both the preset settings panel and the shader parameter panel lay values out as
 * two-column (label | value) rows and pick the same range-aware widgets, so a value
 * behaves identically wherever it is shown.
 */
namespace Effects11UI
{
	/**
	 * @brief Turns an ini key such as "DirectLightingIntensity" into "Direct Lighting Intensity".
	 * Acronyms stay together ("HDRBloom" -> "HDR Bloom") and short joining words are lowercased.
	 */
	std::string PrettifyName(std::string_view a_key);

	/** @brief Case-insensitive substring test; an empty filter matches everything. */
	bool ContainsNoCase(std::string_view a_text, std::string_view a_filter);

	/** @brief Number of decimals that shows a step size without noise (0.01 -> 2, 0.001 -> 3). */
	int DecimalsForStep(float a_step);

	/** @brief Builds a printf format with the given decimals and an optional text prefix ("Day  %.2f"). */
	std::string MakeFormat(int a_decimals, std::string_view a_prefix = {});
	// A row owns its layout. The caller draws help on the label, then the value and its actions.
	struct PropertyRow
	{
		PropertyRow(const char* a_label, bool a_dimmed = false);
		void Value() const { cells.Next(); }
		bool& Actions(const void* a_parameter, int a_period = -1) const;

	private:
		cs::ui::Layout cells{ "row", { cs::ui::Fill(0.44f), cs::ui::Fill(0.56f), cs::ui::Fit() } };
	};

	bool& PopupState(const void* a_parameter, int a_period, bool a_clicked);
	cs::ui::CanvasArea Swatch(const float* a_color, float a_alpha = 1.f, float a_weight = 0.f);
	void WindowTitle(const char* a_title, bool& a_open);

	bool FloatValue(const char* a_id, float* a_value, float a_min, float a_max, float a_step = 0.0f, const char* a_format = "%.3f");

	/** @brief FloatValue for 2 to 4 components sharing one range. */
	bool FloatNValue(const char* a_id, float* a_values, int a_components, float a_min, float a_max, const char* a_format = "%.3f");

	/** @brief Range-aware int editor, clamped to [a_min, a_max]. */
	bool IntValue(const char* a_id, int* a_value, int a_min, int a_max);

	/**
	 * @brief Color editor with a swatch and RGB inputs. HDR colors may exceed 1.
	 * @param a_components 3 for RGB, 4 for RGBA.
	 */
	bool ColorValue(const char* a_id, float* a_color, int a_components, bool a_hdr);

	/** @brief One-slot clipboard so a value can be copied from one setting and pasted into another. */
	namespace Clipboard
	{
		/** @brief Colors are copied as RGB; alpha is left untouched on paste. */
		inline constexpr int kColorComponents = 3;

		void SetFloat(float a_value);
		void SetColor(const float* a_rgb);
		bool HasFloat();
		bool HasColor();
		float GetFloat();
		void GetColor(float* a_rgb);
	}
}
