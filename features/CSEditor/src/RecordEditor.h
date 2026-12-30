#pragma once

#include "Menu/EditSession.h"
#include "World/Forms/FormField.h"

#include <cstddef>
#include <map>
#include <string>

namespace cs::forms
{
	class FormRecord;
}

namespace cs::features::cs_editor
{
	// Edits one weather, cell, lighting template, effect or precipitation.
	class RecordEditor
	{
	public:
		void Draw(ui::EditSession& a_edits);

	private:
		// The record to edit, null for none.
		RE::TESForm* DrawTarget();
		void DrawRecord(const forms::FormType& a_type, forms::FormRecord& a_record, RE::TESForm& a_form, ui::EditSession& a_edits);
		bool DrawRow(const forms::FormType& a_type, forms::FormRecord& a_record, const forms::FormField& a_field, bool a_covered, bool a_header, ui::EditSession& a_edits);
		ui::EditResult DrawLink(const char* a_label, const forms::FormField& a_field, std::string& a_key);

		std::size_t _target = 0;
		// Form keys by target.
		std::map<std::size_t, std::string> _picked;
	};
}
