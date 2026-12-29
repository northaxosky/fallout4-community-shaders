#include "World/FormKey.h"

#include "RE/T/TESFile.h"
#include "RE/T/TESForm.h"

namespace cs::engine
{
	std::string FormKey(const RE::TESForm* a_form)
	{
		const auto* file = a_form ? a_form->GetFile(0) : nullptr;
		if (!file)
			return {};
		return FormatFormKey(a_form->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu), file->GetFilename());
	}
}
