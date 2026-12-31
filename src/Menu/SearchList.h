#pragma once

#include "Menu/UI.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cs::ui
{
	struct ListRow
	{
		std::uint64_t value{};
		std::string label;
		// What the search reads; the label when empty.
		std::string search;
		std::string tooltip;
		// Packed; colors the row's edge. Zero draws none.
		std::uint32_t color{};
		bool marked{};
	};

	// Returns this frame's pick; a_rows runs once, when the list opens.
	std::optional<std::uint64_t> PickFromList(const std::string& a_id, const std::string& a_shown, std::optional<std::uint64_t> a_current,
		const std::function<std::vector<ListRow>()>& a_rows, const char* a_markedOnly = nullptr);
}
