#include "OverlayPanel.h"

#include <algorithm>
#include <format>
#include <tuple>

#include "EditorWidgets.h"
#include "Menu/SettingWidgets.h"
#include "Overlays/PresetOverlays.h"

namespace ui = cs::ui;

namespace
{
	/** @brief A value for tooltips: On/Off, an int, or up to 4 floats with 3 decimals. */
	std::string FormatValue(const Overlays::OverlayValue& a_value)
	{
		switch (a_value.kind) {
		case Overlays::ValueKind::Bool:
			return a_value.values[0] != 0.0f ? "On" : "Off";
		case Overlays::ValueKind::Int:
			return std::format("{}", static_cast<int>(a_value.values[0]));
		default:
			{
				std::string text;
				for (int c = 0; c < a_value.components; ++c)
					text += std::format("{}{:.3f}", c ? ", " : "", a_value.values[c]);
				return text;
			}
		}
	}
}

void OverlayPanel::DrawRowTooltip(const Overlays::RowInfo& a_row)
{
	const auto& overlays = Overlays::Manager::GetSingleton().GetOverlays();
	ui::Separator();
	ui::Text("Changed by preset overlays", { .tone = ui::Tone::kInfo, .wrap = true });
	for (const auto& contribution : a_row.contributions) {
		const auto line = std::format("{}: {} -> {}", overlays[contribution.overlay].DisplayName(), FormatValue(contribution.before), FormatValue(contribution.after));
		ui::Text(line.c_str());
	}
	if (a_row.locked)
		ui::Text("To edit this value, select the last overlay listed as the edit target or turn it off.", { .tone = ui::Tone::kWarning, .wrap = true });
}

void OverlayPanel::Draw(bool& a_open, bool& a_dirty, const Callbacks& a_callbacks)
{
	if (const ui::Panel panel{ "overlays", { .scrollable = true } }; panel) {
		Effects11UI::WindowTitle("Preset Overlays", a_open);
		auto& manager = Overlays::Manager::GetSingleton();
		if (!manager.HasFolder())
			ui::Text("This preset has no enbpresetoverlays folder. Use New overlay to start one.", { .tone = ui::Tone::kMuted, .wrap = true });
		if (const auto& failedFile = manager.GetFailedWriteFile(); !failedFile.empty()) {
			const auto text = std::format("Could not write {}", failedFile);
			ui::Text(text.c_str(), { .tone = ui::Tone::kError, .wrap = true });
		}
		if (const auto& failedFile = manager.GetFailedReadFile(); !failedFile.empty()) {
			const auto text = std::format("Could not read {}, so its Amount was not saved", failedFile);
			ui::Text(text.c_str(), { .tone = ui::Tone::kError, .wrap = true });
		}

		DrawEditTarget();
		ui::Separator();
		ui::TextInput("search", filter, { .hint = "Search overlays..." });
		DrawOverlayList();
		DrawActiveOrder();
		ui::Separator();
		DrawCreateButtons();
		DrawNamePopup(a_dirty, a_callbacks);
		if (manager.HasDirtyOverlays())
			a_dirty = true;
	}
}

void OverlayPanel::DrawEditTarget()
{
	auto& manager = Overlays::Manager::GetSingleton();
	std::vector<ui::Option<std::string>> choices{ { {}, "Base preset" } };
	for (const auto& overlay : manager.GetOverlays()) {
		if (overlay.error.empty())
			choices.push_back({ overlay.fileName, overlay.DisplayName() });
	}
	auto target = manager.GetEditTarget();
	if (const ui::Field field{ "target", { .label = "Edits go to", .help = "Choosing an overlay turns it on. Edits to preset settings and shader parameters go there." } }; field) {
		if (ui::EditPick(target, choices))
			manager.SetEditTarget(target);
	}
	const auto* current = manager.FindOverlay(manager.GetEditTarget());
	if (current) {
		const auto text = std::format("Edits go to overlay {}", current->DisplayName());
		ui::Text(text.c_str(), { .tone = ui::Tone::kWarning, .wrap = true });
	}
	if (manager.AllRowsLocked())
		ui::Text("This overlay's Amount is 0, so edits cannot be recorded. Raise its Amount to edit.", { .tone = ui::Tone::kWarning, .wrap = true });
}

void OverlayPanel::RefreshOrder()
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto& query = filter.Text();
	if (orderGeneration == manager.GetGeneration() && orderFilter == query)
		return;
	orderGeneration = manager.GetGeneration();
	orderFilter = query;

	const auto& overlays = manager.GetOverlays();
	order.clear();
	for (size_t i = 0; i < overlays.size(); ++i) {
		const auto& overlay = overlays[i];
		if (Effects11UI::ContainsNoCase(overlay.DisplayName(), query) || Effects11UI::ContainsNoCase(overlay.uiGroups, query) ||
			Effects11UI::ContainsNoCase(overlay.uiDesc, query) || Effects11UI::ContainsNoCase(overlay.fileName, query))
			order.push_back(i);
	}
	std::sort(order.begin(), order.end(), [&](size_t a_left, size_t a_right) {
		const auto& left = overlays[a_left];
		const auto& right = overlays[a_right];
		return std::tie(left.uiGroups, left.uiOrdering, left.fileName) < std::tie(right.uiGroups, right.uiOrdering, right.fileName);
	});
}

void OverlayPanel::DrawOverlayList()
{
	RefreshOrder();
	const auto& overlays = Overlays::Manager::GetSingleton().GetOverlays();
	if (!filter.Empty() && order.empty()) {
		const auto text = std::format("No overlays match \"{}\".", filter.Text());
		ui::Text(text.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
		return;
	}

	for (size_t start = 0; start < order.size();) {
		const auto& group = overlays[order[start]].uiGroups;
		size_t end = start;
		while (end < order.size() && overlays[order[end]].uiGroups == group)
			++end;

		if (const ui::Section header{ std::format("group-{}", group), { .title = group.empty() ? "Other overlays" : group.c_str(), .collapsible = filter.Empty() } }; header) {
			for (size_t i = start; i < end; ++i)
				DrawOverlayRow(order[i]);
		}
		start = end;
	}
}

void OverlayPanel::DrawOverlayRow(size_t a_index)
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto& overlay = manager.GetOverlays()[a_index];
	const ui::Id id{ overlay.fileName };
	const bool failed = !overlay.error.empty();
	bool enabled = manager.IsActive(overlay.fileName);
	const std::string label = failed ? overlay.DisplayName() + " " + "(failed to load)" : overlay.DisplayName();
	{
		const ui::Disabled disable{ failed };
		if (ui::Toggle("active", enabled, { .label = label }))
			manager.SetEnabled(overlay.fileName, enabled);
	}
	DrawOverlayTooltip(a_index);
	if (enabled && overlay.HasAmountSlider()) {
		float amount = overlay.amount;
		const std::string format = Effects11UI::MakeFormat(Effects11UI::DecimalsForStep(overlay.amountStep), "Amount");
		const auto edit = ui::Numeric("amount", amount, { .min = overlay.amountMin, .max = overlay.amountMax, .format = format, .clamp = true, .dragSpeed = overlay.amountStep });
		if (edit.changed)
			manager.SetAmount(overlay.fileName, amount);
		if (edit.completed)
			manager.SaveAmount(overlay.fileName);
	}
}

void OverlayPanel::DrawOverlayTooltip(size_t a_index)
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto& overlay = manager.GetOverlays()[a_index];
	const ui::Tooltip tooltip{};
	if (!tooltip)
		return;
	ui::Text(overlay.DisplayName().c_str());
	ui::Text(overlay.fileName.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
	if (!overlay.uiDesc.empty())
		ui::Text(overlay.uiDesc.c_str());
	if (!overlay.incompatible.empty()) {
		const auto text = std::format("Incompatible with {}. Turning this on turns those off.", Overlays::JoinList(overlay.incompatible));
		ui::Text(text.c_str(), { .tone = ui::Tone::kWarning, .wrap = true });
	}
	if (const size_t unused = manager.UnmappedCount(a_index)) {
		const auto text = std::format("{} of {} parameters are not used by Effects 11.", unused, overlay.ops.size());
		ui::Text(text.c_str(), { .tone = ui::Tone::kMuted, .wrap = true });
	}
	if (!overlay.error.empty())
		ui::Text("Could not read the file.", { .tone = ui::Tone::kError, .wrap = true });
}

void OverlayPanel::DrawActiveOrder()
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto& active = manager.GetActive();
	if (active.empty())
		return;
	// FO4: DearModdingUI has no SeparatorText; a separator and a line of text stand for it.
	ui::Separator();
	ui::Text("Active order (the last one wins)");

	std::string moveName;
	int moveDelta = 0;
	for (size_t i = 0; i < active.size(); ++i) {
		const ui::Id id{ active[i] };
		const ui::Layout row{ "position", { ui::Fit(), ui::Fit(), ui::Fill() } };
		row.Next();
		if (ui::Button({ .label = "Up", .tooltip = "Apply earlier", .enabled = i != 0 })) {
			moveName = active[i];
			moveDelta = -1;
		}
		row.Next();
		if (ui::Button({ .label = "Down", .tooltip = "Apply later", .enabled = i + 1 < active.size() })) {
			moveName = active[i];
			moveDelta = 1;
		}
		row.Next();
		const auto* overlay = manager.FindOverlay(active[i]);
		ui::Text(overlay ? overlay->DisplayName().c_str() : active[i].c_str());
	}
	if (!moveName.empty())
		manager.Move(moveName, moveDelta);  // after the loop, since it reorders the list being drawn
}

void OverlayPanel::DrawCreateButtons()
{
	if (ui::Button({ .label = "New overlay", .tooltip = "Create an empty overlay and make it the edit target." })) {
		pendingFromChanges = false;
		openNamePopup = true;
		focusNameField = true;
	}
	if (ui::Button({ .label = "New overlay from unsaved changes",
			.tooltip = "Move unsaved edits out of the base preset. Unsaved technique choices and per-weather toggles will be discarded." })) {
		pendingFromChanges = true;
		openNamePopup = true;
		focusNameField = true;
	}
}

void OverlayPanel::DrawNamePopup(bool& a_dirty, const Callbacks& a_callbacks)
{
	if (focusNameField)
		pendingName.Replace({});
	const ui::Popup popup{ "name", openNamePopup };
	if (!popup)
		return;
	ui::Text("Overlay name");
	const auto edit = ui::TextInput("entry", pendingName, { .requestFocus = focusNameField });
	focusNameField = false;
	const auto& name = pendingName.Text();
	const bool valid = name.find_first_not_of(" \t") != std::string::npos;
	const ui::Layout buttons{ "create", { ui::Fill(), ui::Fill() } };
	buttons.Next();
	const bool create = ui::Button({ .label = "Create", .style = ui::ButtonStyle::kPrimary, .enabled = valid }) || (edit.submitted && valid);
	if (create) {
		auto& manager = Overlays::Manager::GetSingleton();
		if (pendingFromChanges)
			a_dirty |= !manager.CreateOverlayFromChanges(name, a_callbacks.revert);  // the revert cleared the flag
		else
			manager.CreateOverlay(name);
		openNamePopup = false;
	}
	buttons.Next();
	if (ui::Button({ .label = "Cancel" }))
		openNamePopup = false;
}
