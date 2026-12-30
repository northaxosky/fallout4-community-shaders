#include "World/FormKey.h"

#include "RE/T/TESDataHandler.h"
#include "RE/T/TESFile.h"
#include "RE/T/TESForm.h"
#include "RE/T/TESObjectCELL.h"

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

	bool IsPluginLoaded(std::string_view a_plugin)
	{
		auto* dataHandler = RE::TESDataHandler::GetSingleton();
		const auto* file = dataHandler ? dataHandler->LookupModByName(a_plugin) : nullptr;
		return file && file->compileIndex != 0xFF;
	}
}
