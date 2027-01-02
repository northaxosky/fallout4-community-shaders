#pragma once

#include "LightAuthoring.h"

#include <RE/T/TESForm.h>

#include <spdlog/spdlog.h>

#include <cstddef>
#include <unordered_map>
#include <vector>

namespace cs::features::light_limit_fix
{
	// The authored values by runtime form ID; the owner locks it.
	class LightStore
	{
	public:
		void SetFiles(std::vector<LightDefinition> a_definitions) { _files = std::move(a_definitions); }
		void SetEditor(std::vector<LightDefinition> a_definitions) { _editor = std::move(a_definitions); }

		// Resolves every definition; returns the count and logs what it drops.
		std::size_t Rebuild(spdlog::logger* a_log = nullptr);

		// One light's values; a reference of 0 leaves the placed light out.
		AuthoredLight Find(RE::TESFormID a_form, RE::TESFormID a_reference) const;

	private:
		std::vector<LightDefinition> _files, _editor;
		std::unordered_map<RE::TESFormID, AuthoredLight> _forms, _references;
	};
}
