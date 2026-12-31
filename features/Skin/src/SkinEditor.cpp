#include "SkinEditor.h"

#include "Log.h"
#include "Menu/MaterialRecords.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "SkinSurfaces.h"

#include <format>

namespace cs::features::skin
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skin");

		// Reset gives the value back to the common settings.
		bool EditParameter(const Parameter& a_parameter, std::optional<float>& a_value, const Settings& a_common)
		{
			// The common settings hold the plain key on this page.
			const std::string id = std::format("skin-material-{}", a_parameter.key);
			const ui::FieldSpec spec{ id, { .label = a_parameter.label, .help = a_parameter.help, .format = a_parameter.range.max <= 0.1f ? "%.4f" : "%.3f", .flags = dmui::ui::SliderFlags::kAlwaysClamp } };
			float value = a_value.value_or(a_parameter.Get(a_common));
			return ui::DrawField(
				spec, a_value.has_value(),
				[&](const char* a_label) {
					ui::EditResult result;
					if (a_parameter.toggle) {
						bool enabled = value != 0.0f;
						result = ui::EditControl(a_label, spec, enabled, {});
						value = enabled ? 1.0f : 0.0f;
					} else {
						result = ui::EditControl(a_label, spec, value, a_parameter.range);
					}
					if (result.changed)
						a_value = value;
					return result;
				},
				[&] { a_value.reset(); })
			    .changed;
		}
	}

	void SkinEditor::Draw(SkinLibrary& a_library, SkinSurfaces& a_surfaces, const Settings& a_common)
	{
		const ui::Section section{ "skin-materials", "Material Settings" };
		if (!section)
			return;
		const auto& records = a_library.Records();
		ui::DrawStatusText(L, std::format("{} skin material files loaded this session, {} rejected.", a_library.FileCount(), a_library.Rejected()), dmui::TextTone::kInherit);
		const auto& characters = a_library.Characters();
		ui::DrawStatusText(L, std::format("{} character files in use.", characters.Count()), dmui::TextTone::kInherit);
		for (const auto& problem : characters.Problems())
			ui::DrawStatusText(L, problem, dmui::TextTone::kWarning);
		if (ui::DrawButtonField({ "skin-reload", { .label = "Material files", .help = "Reads the material and character files again and drops unsaved changes." } }, "Reload")) {
			a_library.Reload();
			a_surfaces.Refresh();
		}
		if (a_library.FileCount() == 0)
			return;
		ui::DrawRecordPick({ "skin-material", { .label = "Material", .help = "Files beside the skin textures of characters seen this session." } }, records, _selected, _search, &SkinLibrary::IsFile);
		const auto* record = records.Get(_selected);
		if (!record)
			return;

		auto material = *a_library.Rows().Shaded(_selected);
		for (std::size_t i = 0; i < kTextureCount; ++i) {
			if (const auto& path = material.textures[i]; path && !path->empty())
				ui::DrawStatusText(L, std::format("{}: {}", kTextureNames[i], *path), dmui::TextTone::kInherit);
		}
		bool changed = false;
		for (std::size_t i = 0; i < kParameters.size(); ++i)
			changed |= EditParameter(kParameters[i], material.parameters[i], a_common);
		if (changed) {
			a_library.Rows().Edit(_selected, material);
			// The characters that add their layers to this file follow.
			a_surfaces.Refresh();
		}

		const dmui::DisabledScope disabled{ material == record->material };
		if (ui::DrawButtonField({ "skin-save", { .label = "Save material", .help = "Writes the values set here to the material file; the others follow the settings above. A material from an archive is saved as a loose file." } }, "Save")) {
			const auto saved = a_library.Save(*record, material);
			if (saved)
				L->info("Skin material '{}' saved.", record->name);
			else
				L->error("Skin material '{}' was not saved: {}", record->name, saved.error());
			ui::NotifyMaterialSave(record->name, saved);
		}
	}
}
