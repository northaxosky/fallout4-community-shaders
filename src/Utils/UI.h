#pragma once

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <functional>
#include <string>
#include <vector>

namespace Util
{
	// Scales pixel sizes that were tuned for 21 px body text, its height at 1080p.
	inline float GetUIScale()
	{
		return dmui::ui::Metrics().unit / 21.0f;
	}

	inline std::string TimeAgoString(std::chrono::steady_clock::time_point a_time)
	{
		const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - a_time).count();
		return seconds < 60 ? std::format("{}s ago", seconds) : seconds < 3600 ? std::format("{}m ago", seconds / 60) :
		                                                                         std::format("{}h ago", seconds / 3600);
	}

	/** @brief Row comparator for one column of a sortable table: (a, b, ascending) -> a before b. */
	template <typename T>
	using TableRowSortFunc = std::function<bool(const T&, const T&, bool)>;

	/** @brief Stable-sorts rows; a column without a comparator keeps the order. */
	template <typename T>
	void SortTableRows(std::vector<T>& rows, const dmui::ui::Table& table, const std::vector<TableRowSortFunc<T>>& customSorts)
	{
		const auto column = table.SortColumn();
		if (!column || *column >= customSorts.size())
			return;
		std::stable_sort(rows.begin(), rows.end(), [&comparator = customSorts[*column], ascending = !table.SortDescending()](const T& a, const T& b) {
			return comparator(a, b, ascending);
		});
	}
}
