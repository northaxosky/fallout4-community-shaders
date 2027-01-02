#pragma once

#include "Menu/UI.h"

#include <algorithm>
#include <compare>
#include <cstdint>
#include <string>
#include <vector>

namespace cs::features::performance_overlay
{
	std::string Milliseconds(float a_value);
	ui::Tone ComparisonTone(float a_left, float a_right);
	void DrawMilliseconds(float a_value, ui::Tone a_tone = ui::Tone::kInherit, bool a_microseconds = false);
	void DrawDelta(float a_baseline, float a_test);

	// Column 0 sorts by label, the rest by a_metric; summary rows stay last.
	template <class Row, class Metric>
	void SortRows(std::vector<Row>& a_rows, const ui::Table& a_table, Metric a_metric)
	{
		const auto column = a_table.SortColumn();
		if (!column)
			return;
		std::ranges::stable_sort(a_rows, [&, descending = a_table.SortDescending()](const Row& a, const Row& b) {
			if (a.shaderType < 0 || b.shaderType < 0)
				return a.shaderType < 0 && b.shaderType < 0 ? a.shaderType < b.shaderType : a.shaderType >= 0;
			const std::partial_ordering order = *column == 0 ? std::partial_ordering{ a.label <=> b.label } : a_metric(a, *column) <=> a_metric(b, *column);
			return descending ? order > 0 : order < 0;
		});
	}
}
