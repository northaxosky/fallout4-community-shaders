#include "RecordPicker.h"

#include "Menu/SearchList.h"
#include "World/EditorIDs.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cs::features::cs_editor
{
	std::optional<RE::TESForm*> PickRecord(const std::string& a_id, const RE::TESForm* a_current, const RecordChoices& a_choices)
	{
		const auto isEdited = [&](const RE::TESForm& a_form) { return a_choices.edited && a_choices.edited(a_form); };
		const auto describe = [&](const RE::TESForm& a_form) {
			return (a_choices.label ? a_choices.label(a_form) : engine::DescribeForm(&a_form)) + (isEdited(a_form) ? " [edited]" : "");
		};
		const auto rows = [&] {
			std::vector<ui::ListRow> list;
			for (const auto* form : a_choices.records()) {
				const auto id = form->GetFormID();
				auto label = describe(*form);
				auto search = std::format("{} {:08X} {}", engine::DescribeForm(form), id, a_choices.searchLabel ? label : "");
				list.push_back({ .value = id, .label = std::move(label), .search = std::move(search), .tooltip = std::format("Form ID: 0x{:08X}", id), .color = a_choices.color ? a_choices.color(*form) : 0, .marked = isEdited(*form) });
			}
			std::ranges::sort(list, {}, &ui::ListRow::label);
			if (a_choices.optional)
				list.insert(list.begin(), { .label = a_choices.placeholder });
			return list;
		};
		const auto picked = ui::PickFromList(a_id, a_current ? describe(*a_current) : a_choices.placeholder, a_current ? a_current->GetFormID() : 0, rows, a_choices.edited ? "Edited only" : nullptr);
		if (!picked)
			return std::nullopt;
		return RE::TESForm::GetFormByID(static_cast<RE::TESFormID>(*picked));
	}
}
