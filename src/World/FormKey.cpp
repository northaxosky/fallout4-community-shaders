#include "World/FormKey.h"

#include "RE/T/TESDataHandler.h"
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

	RE::TESForm* LookupFormKey(std::string_view a_key)
	{
		const auto parsed = ParseFormKey(a_key);
		auto* dataHandler = RE::TESDataHandler::GetSingleton();
		return parsed && dataHandler ? dataHandler->LookupForm(parsed->first, parsed->second) : nullptr;
	}

	bool IsPluginLoaded(std::string_view a_plugin)
	{
		auto* dataHandler = RE::TESDataHandler::GetSingleton();
		const auto* file = dataHandler ? dataHandler->LookupModByName(a_plugin) : nullptr;
		return file && file->compileIndex != 0xFF;
	}
}
