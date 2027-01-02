#include "LightStore.h"

#include <RE/T/TESDataHandler.h>
#include <RE/T/TESObjectLIGH.h>
#include <RE/T/TESObjectREFR.h>

namespace cs::features::light_limit_fix
{
	std::size_t LightStore::Rebuild(spdlog::logger* a_log)
	{
		_forms.clear();
		_references.clear();
		auto* handler = RE::TESDataHandler::GetSingleton();
		std::size_t count = 0;
		for (const auto* definitions : { &_files, &_editor }) {
			for (const auto& [identity, reference, data] : *definitions) {
				const auto id = handler->LookupFormID(identity.formID, identity.plugin);
				const auto* form = RE::TESForm::GetFormByID(id);
				// Most placed references exist only while their cell is loaded.
				if (!id || (reference ? form && !form->As<RE::TESObjectREFR>() : !form || !form->As<RE::TESObjectLIGH>())) {
					if (a_log)
						a_log->warn("Ignoring LLF identity {}:{:06X}: missing or wrong form type", identity.plugin, identity.formID);
					continue;
				}
				(reference ? _references : _forms)[id].Apply(data);
				++count;
			}
		}
		return count;
	}

	AuthoredLight LightStore::Find(RE::TESFormID a_form, RE::TESFormID a_reference) const
	{
		AuthoredLight result;
		if (const auto it = _forms.find(a_form); it != _forms.end())
			result = it->second;
		if (const auto it = _references.find(a_reference); it != _references.end())
			result.Apply(it->second);
		return result;
	}
}
