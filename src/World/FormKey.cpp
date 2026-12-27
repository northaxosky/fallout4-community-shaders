#include "World/FormKey.h"

#include "World/EditorIDs.h"

#include "RE/T/TESFile.h"
#include "RE/T/TESForm.h"

namespace cs::engine
{
	std::string FormKey(const RE::TESForm* a_form)
	{
		if (!a_form)
			return {};
		const auto* file = a_form->GetFile(0);
		if (!file)
			return {};
		return FormatFormKey(a_form->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu), file->GetFilename());
	}

	std::string DescribeForm(const RE::TESForm* a_form)
	{
		if (!a_form)
			return {};
		auto key = FormKey(a_form);
		if (key.empty())
			key = std::format("{:08X}", a_form->GetFormID());
		const auto editorID = GetEditorID(a_form);
		return editorID.empty() ? key : std::format("{} ({})", editorID, key);
	}
}
