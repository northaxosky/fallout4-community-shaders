#include "Menu/SearchList.h"

#include "Utils/StringCompare.h"

#include <algorithm>
#include <utility>

namespace cs::ui
{
	namespace
	{
		constexpr float kListWidth = 24.0f;
		constexpr float kListHeight = 16.0f;

		// One list is open at a time. UI thread only.
		struct OpenList
		{
			std::string owner;
			dmui::TextInputValue search;
			bool markedOnly = false;
			bool opened = true;
			std::vector<ListRow> rows;
		};

		std::optional<std::uint64_t> DrawRows(const OpenList& a_list, std::optional<std::uint64_t> a_current)
		{
			const auto search = util::ToLowerAscii(a_list.search.Text());
			std::vector<const ListRow*> shown;
			for (const auto& row : a_list.rows) {
				if (row.search.contains(search) && (row.marked || !a_list.markedOnly))
					shown.push_back(&row);
			}
			if (shown.empty()) {
				Text(a_list.rows.empty() ? "Nothing to pick yet." : "Nothing matches.", { .tone = Tone::kDisabled });
				return std::nullopt;
			}
			std::vector<Column> columns{ { .cell = Units(kListWidth) } };
			if (std::ranges::any_of(a_list.rows, [](const ListRow& a_row) { return a_row.color != 0; }))
				columns.insert(columns.begin(), { .cell = Units(0.4f) });
			std::optional<std::uint64_t> picked;
			const Table table{ "rows", { .rowCount = shown.size(), .heightUnits = kListHeight, .noHeader = true, .columns = columns } };
			if (!table)
				return picked;
			for (const auto index : table.Rows()) {
				const auto& row = *shown[index];
				if (columns.size() > 1)
					table.Next({ .background = row.color });
				table.Next();
				const Id id{ row.value };
				if (Selectable(row.label, row.value == a_current))
					picked = row.value;
				if (!row.tooltip.empty())
					TooltipText(row.tooltip);
			}
			return picked;
		}
	}

	std::optional<std::uint64_t> PickFromList(const std::string& a_id, const std::string& a_shown, std::optional<std::uint64_t> a_current,
		const std::function<std::vector<ListRow>()>& a_rows, const char* a_markedOnly)
	{
		static OpenList list;

		if (Button({ .label = a_shown, .icon = "caret-down", .id = a_id })) {
			list = { .owner = a_id, .rows = a_rows() };
			for (auto& row : list.rows)
				row.search = util::ToLowerAscii(row.search.empty() ? row.label : row.search);
		}
		if (list.owner != a_id)
			return std::nullopt;

		bool open = true;
		std::optional<std::uint64_t> picked;
		if (const Popup popup{ a_id, open }; popup) {
			TextInput("search", list.search, { .hint = "Search", .style = TextInputStyle::kSearch, .requestFocus = std::exchange(list.opened, false) });
			if (a_markedOnly)
				Toggle("marked", list.markedOnly, { .label = a_markedOnly });
			picked = DrawRows(list, a_current);
		}
		if (!open || picked)
			list = {};
		return picked;
	}
}
