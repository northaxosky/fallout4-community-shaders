#pragma once

#include "RE/T/TESForm.h"

#include <DearModdingUI/UI.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cs::features::cs_editor
{
	// Every record of a type that a plugin holds; interiors for cells.
	std::vector<RE::TESForm*> GetRecords(RE::ENUM_FORM_ID a_type);

	struct RecordChoices
	{
		// Asked once when the list opens.
		std::function<std::vector<RE::TESForm*>()> records;
		// Shown while no record is picked.
		std::string placeholder;
		// The list also offers no record, named by the placeholder.
		bool optional = false;
		// engine::DescribeForm when empty.
		std::function<std::string(const RE::TESForm&)> label{};
		std::function<dmui::ui::Vec4(const RE::TESForm&)> color{};
	};

	// A dropdown with a search by editor ID and form ID. Holds the record picked
	// this frame, null for none.
	std::optional<RE::TESForm*> PickRecord(const char* a_label, const RE::TESForm* a_current, const RecordChoices& a_choices);
}
