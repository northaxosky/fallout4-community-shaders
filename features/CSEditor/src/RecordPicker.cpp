#include "RecordPicker.h"

#include "Host/HostClient.h"
#include "Menu/SettingWidgets.h"
#include "Utils/StringCompare.h"
#include "World/EditorIDs.h"

#include "RE/T/TESDataHandler.h"
#include "RE/T/TESObjectCELL.h"

#include <algorithm>
#include <format>
#include <ranges>

namespace cs::features::cs_editor
{
	std::vector<RE::TESForm*> GetRecords(RE::ENUM_FORM_ID a_type)
	{
		std::vector<RE::TESForm*> records;
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!data)
			return records;
		const auto add = [&](const auto& a_forms) {
			for (auto* form : a_forms) {
				if (form && form->GetFile(0))
					records.push_back(form);
			}
		};
		if (a_type == RE::ENUM_FORM_ID::kCELL)
			add(data->interiorCells);
		else
			add(data->formArrays[std::to_underlying(a_type)]);
		return records;
	}

	std::optional<RE::TESForm*> PickRecord(const char* a_label, const RE::TESForm* a_current, const RecordChoices& a_choices)
	{
		struct Row
		{
			RE::TESForm* form;
			std::string label;
			// Lowercase, without what the label adds to the name.
			std::string search;
		};
		// Only one dropdown is open at a time.
		struct List
		{
			std::string owner;
			std::string search;
			std::vector<Row> rows;
		};
		static List list;

		const auto describe = [&](const RE::TESForm& a_form) { return a_choices.label ? a_choices.label(a_form) : engine::DescribeForm(&a_form); };
		const auto preview = a_current ? describe(*a_current) : a_choices.placeholder;
		if (!dmui::ui::BeginCombo(a_label, preview.c_str())) {
			if (list.owner == a_label)
				list = {};
			return std::nullopt;
		}
		if (list.owner != a_label) {
			list = { .owner = a_label };
			for (auto* form : a_choices.records())
				list.rows.push_back({ form, describe(*form), util::ToLowerAscii(std::format("{} {:08X}", engine::DescribeForm(form), form->GetFormID())) });
			std::ranges::sort(list.rows, {}, &Row::label);
			if (a_choices.optional)
				list.rows.insert(list.rows.begin(), Row{ nullptr, a_choices.placeholder, {} });
		}
		static_cast<void>(host::HostClient::Get().Client().DrawSearchInput("##record-search", "Search", list.search));
		const auto search = util::ToLowerAscii(list.search);
		std::optional<RE::TESForm*> picked;
		for (const auto& row : list.rows | std::views::filter([&](const Row& a_row) { return a_row.search.contains(search); })) {
			const auto id = row.form ? row.form->GetFormID() : 0;
			const bool colored = row.form && a_choices.color;
			if (colored)
				dmui::ui::PushStyleColor(dmui::ui::Color::kText, a_choices.color(*row.form));
			if (dmui::ui::Selectable(std::format("{}##{:08X}", row.label, id).c_str(), row.form == a_current))
				picked = row.form;
			if (colored)
				dmui::ui::PopStyleColor();
			if (row.form)
				ui::Tooltip("Form ID: 0x%08X", id);
			if (row.form == a_current)
				dmui::ui::SetItemDefaultFocus();
		}
		dmui::ui::EndCombo();
		return picked;
	}
}
