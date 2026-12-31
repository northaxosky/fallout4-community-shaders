#pragma once

#include "RE/T/TESForm.h"

#include <DearModdingUI/UI.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cs::features::cs_editor
{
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
		// The search also reads the label.
		bool searchLabel = false;
		std::function<dmui::ui::Vec4(const RE::TESForm&)> color{};
		// Marks edited records and offers to list them alone.
		std::function<bool(const RE::TESForm&)> edited{};
	};

	// Searches editor and form IDs. Holds the pick of this frame, null for none.
	std::optional<RE::TESForm*> PickRecord(const char* a_label, const RE::TESForm* a_current, const RecordChoices& a_choices);
}
