#include "Menu/Menu.h"

#include "Menu/SettingsLayout.h"
#include "Render/FrameDispatcher.h"
#include "Settings/PresetManager.h"

#include <format>
#include <span>
#include <string>
#include <vector>

namespace cs
{
	void Menu::DrawPresets(dmui::Client& a_client)
	{
		auto& presets = PresetManager::Get();
		const auto& list = presets.List();
		if (presets.pendingComboIdentity.empty() && !list.empty())
			presets.pendingComboIdentity = list.front().identity;

		(void)DrawSectionTable(a_client, { "section-presets", "Presets", "presets", "draw presets table" }, [&] {
			if (!ui::DrawRow(a_client, "active-preset", "Active preset", "", [&](auto&) {
					return dmui::DrawStyledText(
						a_client,
						presets.activeName.empty() ?
							"(none)" :
							presets.activeName);
				}))
				return false;
			if (!presets.lastError.empty()) {
				if (!ui::DrawRow(a_client, "preset-error", "Preset error", "", dmui::RowPresentation::Layout::kFullSpan, [&](auto&) -> bool { return dmui::DrawStyledText(a_client, presets.lastError, { .tone = dmui::TextTone::kStatusError }); }))
					return false;
			}

			if (!ui::DrawRow(a_client, "preset-selection", "Preset", "", [&](auto&) {
					std::vector<dmui::ChoiceOption<std::string>> options;
					options.reserve(list.size());
					for (const auto& preset : list) {
						options.push_back({ preset.identity,
							std::format(
								"{}: {}",
								preset.builtin ? "B" : "U",
								preset.name),
							preset.identity });
					}
					const auto selection = dmui::DrawChoice<std::string>(
						"preset-selection-choice",
						presets.pendingComboIdentity,
						std::span<const dmui::ChoiceOption<std::string>>{
							options },
						"(no presets found)");
					if (selection.changed)
						presets.pendingComboIdentity = *selection.selected;
					return true;
				}))
				return false;

			const auto* pending = presets.FindByIdentity(presets.pendingComboIdentity);
			const auto* active = presets.FindByIdentity(presets.activeIdentity);
			if (!ui::DrawRow(a_client, "preset-actions", "", "", dmui::RowPresentation::Layout::kFullSpan, [&](auto&) -> bool {
					{
						const dmui::DisabledScope disabled{ !pending };
						if (dmui::ui::Button("Load") && pending) {
							render::PostToFrame([&presets, meta = *pending] {
								std::string error;
								if (!presets.Apply(meta, error))
									presets.lastError = "Load failed: " + error;
								else
									presets.lastError.clear();
							});
						}
					}

					dmui::ui::SameLine();
					{
						const dmui::DisabledScope disabled{ !active || active->builtin };
						if (dmui::ui::Button("Save") && active && !active->builtin) {
							std::string error;
							if (!presets.Overwrite(*active, error))
								presets.lastError = "Save failed: " + error;
							else
								presets.lastError.clear();
							active = presets.FindByIdentity(presets.activeIdentity);
						}
					}

					dmui::ui::SameLine();
					if (dmui::ui::Button("Save As...") && !_dialog.Active()) {
						const DMUI_DialogDescriptor descriptor{
							DMUI_DIALOG_KIND_TEXT_ENTRY,
							"Save Preset As",
							"Enter a unique preset name using ASCII letters, digits, underscore, or hyphen.",
							"Save",
							"Cancel",
							"Preset name (1-64 characters)",
							"",
							65u
						};
						StartDialog(a_client, descriptor, [](std::string_view a_text) -> std::optional<std::string> {
							if (std::string error; !PresetManager::Get().SaveAs(a_text, error))
								return error;
							ShowToast("Preset saved", 2.5, DMUI_STATUS_SEVERITY_SUCCESS, std::string(a_text));
							return std::nullopt;
						});
					}

					dmui::ui::SameLine();
					{
						const dmui::DisabledScope disabled{ !active || active->builtin };
						if (dmui::ui::Button("Delete") && active && !active->builtin &&
							!_dialog.Active()) {
							const PresetMeta target{ active->name, active->identity, active->path, false };
							const auto body = std::format(
								"Delete preset '{}'? File is removed from disk. This cannot be undone.",
								active->name);
							const DMUI_DialogDescriptor descriptor{
								DMUI_DIALOG_KIND_CONFIRM,
								"Delete Preset",
								body.c_str(),
								"Delete",
								"Cancel",
								nullptr,
								nullptr,
								1u
							};
							StartDialog(a_client, descriptor, [target](std::string_view) -> std::optional<std::string> {
								auto& manager = PresetManager::Get();
								std::string error;
								if (!manager.Delete(target, error))
									return error;
								manager.Refresh();
								manager.ClearActive();
								if (!manager.SaveCoreConfig())
									return "Preset was deleted, but preset configuration could not be persisted.";
								manager.lastError.clear();
								ShowToast("Preset deleted", 2.5, DMUI_STATUS_SEVERITY_SUCCESS, target.name);
								return std::nullopt;
							});
						}
					}

					dmui::ui::SameLine();
					if (dmui::ui::Button("Refresh")) {
						presets.Refresh();
						if (!presets.FindByIdentity(presets.pendingComboIdentity))
							presets.pendingComboIdentity.clear();
						presets.lastError.clear();
					}
					return true;
				}))
				return false;

			return ui::DrawRow(a_client, "preset-auto-load", "Auto-load on boot", "", [&](auto&) {
				if (dmui::ui::Checkbox("##auto-load", &presets.autoLoadOnBoot))
					(void)presets.SaveCoreConfig();
				return true;
			});
		});
	}
}
