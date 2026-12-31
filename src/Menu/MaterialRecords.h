#pragma once

#include "Host/HostClient.h"
#include "Materials/MaterialRegistry.h"
#include "Menu/SettingField.h"

#include <DearModdingUI/Client.h>
#include <DearModdingUI/UI.h>

#include <expected>
#include <format>
#include <string>

namespace cs::ui
{
	// A searchable dropdown of the records that pass a_shown, by name.
	template <class Material>
	void DrawRecordPick(const FieldSpec& a_spec, const materials::MaterialRegistry<Material>& a_registry, materials::RecordId& a_selected, std::string& a_search, bool (*a_shown)(const materials::MaterialRecord<Material>&) = nullptr)
	{
		DrawActionField(a_spec, [&](const char* a_label) {
			const auto* selected = a_registry.Get(a_selected);
			if (!dmui::ui::BeginCombo(a_label, selected ? selected->name.c_str() : "Select a material")) {
				a_search.clear();
				return EditResult{};
			}
			static_cast<void>(host::HostClient::Get().Client().DrawSearchInput(std::format("##{}-search", a_spec.id).c_str(), "Search", a_search));
			for (std::size_t index = 0; index < a_registry.Count(); ++index) {
				const auto* record = a_registry.Get(static_cast<materials::RecordId>(a_registry.First() + index));
				if (!record || (a_shown && !a_shown(*record)) || !dmui::ContainsFolded(record->name, a_search))
					continue;
				if (dmui::ui::Selectable(record->name.c_str(), record->id == a_selected))
					a_selected = record->id;
			}
			dmui::ui::EndCombo();
			return EditResult{};
		});
	}

	inline void NotifyMaterialSave(const std::string& a_name, const std::expected<void, std::string>& a_saved)
	{
		auto& client = host::HostClient::Get();
		if (a_saved)
			client.PostNotification(DMUI_STATUS_SEVERITY_SUCCESS, a_name, 3000, "Material saved");
		else
			client.PostNotification(DMUI_STATUS_SEVERITY_ERROR, std::format("{}: {}", a_name, a_saved.error()), 5000, "Material not saved");
	}
}
