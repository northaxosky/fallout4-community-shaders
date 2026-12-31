#pragma once

#include "Host/HostClient.h"
#include "Materials/MaterialRegistry.h"
#include "Menu/SearchList.h"
#include "Menu/SettingField.h"

#include <expected>
#include <format>
#include <string>
#include <vector>

namespace cs::ui
{
	// A searchable dropdown of the records, by name.
	template <class Material>
	void DrawRecordPick(const FieldSpec& a_spec, const materials::MaterialRegistry<Material>& a_registry, materials::RecordId& a_selected)
	{
		DrawActionField(a_spec, [&] {
			const auto* selected = a_registry.Get(a_selected);
			const auto picked = PickFromList(std::string(a_spec.id), selected ? selected->name : "Select a material", static_cast<std::uint64_t>(a_selected), [&] {
				std::vector<ListRow> rows;
				for (std::size_t index = 0; index < a_registry.IdCount(); ++index) {
					// A moved record is listed once, under its new id.
					if (const auto* record = a_registry.Get(a_registry.IdAt(index)); record && record->id == a_registry.IdAt(index))
						rows.push_back({ .value = static_cast<std::uint64_t>(record->id), .label = record->name });
				}
				return rows;
			});
			if (picked)
				a_selected = static_cast<materials::RecordId>(*picked);
		});
	}

	inline void NotifyMaterialSave(const std::string& a_name, const std::expected<void, std::string>& a_saved)
	{
		auto& client = host::HostClient::Get();
		if (a_saved)
			client.PostNotification(dmui::Severity::kSuccess, a_name, 3.0f, "Material saved");
		else
			client.PostNotification(dmui::Severity::kError, std::format("{}: {}", a_name, a_saved.error()), 5.0f, "Material not saved");
	}
}
