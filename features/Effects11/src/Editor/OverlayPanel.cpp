#include "OverlayPanel.h"

#include <algorithm>
#include <cfloat>
#include <format>
#include <tuple>

#include "EditorWidgets.h"
#include "Overlays/PresetOverlays.h"
#include "Utils/UI.h"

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
	dmui::ui::Separator();
	Util::Text::Info("%s", "Changed by preset overlays:");
	for (const auto& contribution : a_row.contributions) {
		const auto line = std::format("{}: {} -> {}", overlays[contribution.overlay].DisplayName(), FormatValue(contribution.before), FormatValue(contribution.after));
		dmui::ui::TextUnformatted(line.c_str());
	}
	if (a_row.locked)
		Util::Text::WrappedWarning("%s", "Locked: make the last overlay listed the edit target in Preset Overlays, or turn it off, to edit this.");
}

namespace
{
	/** @brief Width of the overlay name field, in font heights. */
	constexpr float kNameFieldWidthEm = 18.0f;

	// FO4: DearModdingUI draws no icon glyph in a client button, so Util::IconButton's chevron is a triangle drawn on a plain button.
	bool ArrowButton(const char* a_id, bool a_up, const char* a_tooltip)
	{
		const float size = dmui::ui::GetFrameHeight();
		const dmui::ui::Vec2 min = dmui::ui::GetCursorScreenPos();
		const bool clicked = dmui::ui::Button(a_id, { size, size });
		const float inset = size * 0.3f;
		const float tip = a_up ? min.y + inset : min.y + size - inset;
		const float base = a_up ? min.y + size - inset : min.y + inset;
		dmui::ui::WindowDrawList().AddTriangleFilled({ min.x + size * 0.5f, tip }, { min.x + inset, base }, { min.x + size - inset, base },
			dmui::ui::GetColorU32(dmui::ui::Color::kText));
		Util::AddTooltip(a_tooltip, Util::kTooltipWhenDisabled);
		return clicked;
	}
}

void OverlayPanel::Draw(bool& a_open, bool& a_dirty, const Callbacks& a_callbacks)
{
	const dmui::ui::Vec2 size = a_callbacks.placeWindow();
	// FO4: DearModdingUI has no client windows, so Util::BeginWithRoundedClose becomes a titled panel of the editor's page.
	if (Effects11UI::BeginWindowPanel("Effects11Overlays", "Preset Overlays", &a_open, size)) {
		auto& manager = Overlays::Manager::GetSingleton();
		dmui::ui::PushTextWrapPos(0.0f);
		if (!manager.HasFolder())
			Util::TextUnformattedDisabled("This preset has no enbpresetoverlays folder. Use New overlay to start one.");
		if (const auto& failedFile = manager.GetFailedWriteFile(); !failedFile.empty()) {
			const auto text = std::format("Could not write {}", failedFile);
			Util::Text::WrappedError("%s", text.c_str());
		}
		if (const auto& failedFile = manager.GetFailedReadFile(); !failedFile.empty()) {
			const auto text = std::format("Could not read {}, so its Amount was not saved", failedFile);
			Util::Text::WrappedError("%s", text.c_str());
		}
		dmui::ui::PopTextWrapPos();

		DrawEditTarget();
		dmui::ui::Separator();
		a_callbacks.searchBar(filter);
		// FO4: a scrollable panel without its own background stands for the child window; it is ended only when it began.
		if (dmui::ui::BeginPanel("##overlays", { 0.0f, -FLT_MIN }, dmui::ui::PanelFlags::kScrollable | dmui::ui::PanelFlags::kNoBackground)) {
			DrawOverlayList();
			DrawActiveOrder();
			dmui::ui::Separator();
			DrawCreateButtons();
			dmui::ui::EndPanel();
		}
		DrawNamePopup(a_dirty, a_callbacks);
		if (manager.HasDirtyOverlays())
			a_dirty = true;
		Effects11UI::EndWindowPanel();
	}
}

void OverlayPanel::DrawEditTarget()
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto* current = manager.FindOverlay(manager.GetEditTarget());
	const std::string preview = current ? current->DisplayName() : "Base preset";

	// FO4: no AlignTextToFramePadding in DearModdingUI, and lowering the cursor would lower the combo that shares the line.
	dmui::ui::TextUnformatted("Edits go to");
	dmui::ui::SameLine();
	dmui::ui::SetNextItemWidth(-FLT_MIN);
	if (dmui::ui::BeginCombo("##editTarget", preview.c_str())) {
		if (Util::Selectable("Base preset", !current))
			manager.SetEditTarget({});
		for (const auto& overlay : manager.GetOverlays()) {
			if (!overlay.error.empty())
				continue;
			dmui::ui::PushID(overlay.fileName.c_str());
			if (Util::Selectable(overlay.DisplayName().c_str(), current == &overlay))
				manager.SetEditTarget(overlay.fileName);
			dmui::ui::PopID();
		}
		dmui::ui::EndCombo();
	}
	Util::AddTooltip("Where edits in the Effects 11 and Shader Parameters panels are saved.\nChoosing an overlay turns it on.");

	if (current) {
		const auto text = std::format("Edits go to overlay {}", current->DisplayName());
		Util::Text::WrappedWarning("%s", text.c_str());
	}
	if (manager.AllRowsLocked())
		Util::Text::WrappedWarning("%s", "This overlay's Amount is 0, so edits cannot be recorded. Raise its Amount to edit.");
}

void OverlayPanel::RefreshOrder()
{
	auto& manager = Overlays::Manager::GetSingleton();
	if (orderGeneration == manager.GetGeneration() && orderFilter == filter)
		return;
	orderGeneration = manager.GetGeneration();
	orderFilter = filter;

	const auto& overlays = manager.GetOverlays();
	order.clear();
	for (size_t i = 0; i < overlays.size(); ++i) {
		const auto& overlay = overlays[i];
		if (Effects11UI::ContainsNoCase(overlay.DisplayName(), filter) || Effects11UI::ContainsNoCase(overlay.uiGroups, filter) ||
			Effects11UI::ContainsNoCase(overlay.uiDesc, filter) || Effects11UI::ContainsNoCase(overlay.fileName, filter))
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
	if (!filter.empty() && order.empty()) {
		const auto text = std::format("No overlays match \"{}\".", filter);
		Util::TextUnformattedDisabled(text.c_str());
		return;
	}

	for (size_t start = 0; start < order.size();) {
		const auto& group = overlays[order[start]].uiGroups;
		size_t end = start;
		while (end < order.size() && overlays[order[end]].uiGroups == group)
			++end;

		const std::string label = std::format("{}###grp_{}", group.empty() ? "Other overlays" : group.c_str(), group);
		// FO4: DearModdingUI has no SetNextItemOpen, so while searching the group's rows are drawn whatever the header's state.
		if (dmui::ui::CollapsingHeader(label.c_str(), dmui::ui::TreeNodeFlags::kDefaultOpen) || !filter.empty()) {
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
	dmui::ui::PushID(overlay.fileName.c_str());

	const bool failed = !overlay.error.empty();
	bool enabled = manager.IsActive(overlay.fileName);
	const std::string label = failed ? overlay.DisplayName() + " " + "(failed to load)" : overlay.DisplayName();
	{
		const Util::DisableGuard disable(failed);
		if (dmui::ui::Checkbox(label.c_str(), &enabled))
			manager.SetEnabled(overlay.fileName, enabled);
	}
	if (dmui::ui::IsItemHovered(dmui::ui::HoveredFlags::kAllowWhenDisabled))
		DrawOverlayTooltip(a_index);

	if (enabled && overlay.HasAmountSlider()) {
		float amount = overlay.amount;
		const std::string format = Effects11UI::MakeFormat(Effects11UI::DecimalsForStep(overlay.amountStep), "Amount");
		dmui::ui::SetNextItemWidth(-FLT_MIN);
		if (Effects11UI::FloatValue("##amount", &amount, overlay.amountMin, overlay.amountMax, overlay.amountStep, format.c_str()))
			manager.SetAmount(overlay.fileName, amount);
		if (dmui::ui::IsItemDeactivatedAfterEdit())
			manager.SaveAmount(overlay.fileName);
	}
	dmui::ui::PopID();
}

void OverlayPanel::DrawOverlayTooltip(size_t a_index)
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto& overlay = manager.GetOverlays()[a_index];
	if (!dmui::ui::BeginTooltip())
		return;
	dmui::ui::PushTextWrapPos(dmui::ui::GetFontSize() * Effects11UI::kTooltipWrapEm);
	dmui::ui::TextUnformatted(overlay.DisplayName().c_str());
	Util::TextUnformattedDisabled(overlay.fileName.c_str());
	if (!overlay.uiDesc.empty())
		dmui::ui::TextUnformatted(overlay.uiDesc.c_str());
	if (!overlay.incompatible.empty()) {
		const auto text = std::format("Incompatible with: {}. Turning this on turns those off.", Overlays::JoinList(overlay.incompatible));
		Util::Text::WrappedWarning("%s", text.c_str());
	}
	if (const size_t unused = manager.UnmappedCount(a_index)) {
		const auto text = std::format("{} of {} parameters are not used by Effects 11.", unused, overlay.ops.size());
		Util::TextUnformattedDisabled(text.c_str());
	}
	if (!overlay.error.empty())
		Util::Text::WrappedError("%s", "Could not read the file.");
	dmui::ui::PopTextWrapPos();
	dmui::ui::EndTooltip();
}

void OverlayPanel::DrawActiveOrder()
{
	auto& manager = Overlays::Manager::GetSingleton();
	const auto& active = manager.GetActive();
	if (active.empty())
		return;
	// FO4: DearModdingUI has no SeparatorText; a separator and a line of text stand for it.
	dmui::ui::Separator();
	dmui::ui::TextUnformatted("Active order (the last one wins)");

	std::string moveName;
	int moveDelta = 0;
	for (size_t i = 0; i < active.size(); ++i) {
		dmui::ui::PushID(active[i].c_str());
		{
			const Util::DisableGuard disable(i == 0);
			if (ArrowButton("##up", true, "Apply earlier")) {
				moveName = active[i];
				moveDelta = -1;
			}
		}
		dmui::ui::SameLine();
		{
			const Util::DisableGuard disable(i + 1 == active.size());
			if (ArrowButton("##down", false, "Apply later")) {
				moveName = active[i];
				moveDelta = 1;
			}
		}
		dmui::ui::SameLine();
		const auto* overlay = manager.FindOverlay(active[i]);
		dmui::ui::TextUnformatted(overlay ? overlay->DisplayName().c_str() : active[i].c_str());
		dmui::ui::PopID();
	}
	if (!moveName.empty())
		manager.Move(moveName, moveDelta);  // after the loop, since it reorders the list being drawn
}

void OverlayPanel::DrawCreateButtons()
{
	if (Util::Button("New overlay")) {
		pendingFromChanges = false;
		openNamePopup = true;
	}
	Util::AddTooltip("Creates an empty overlay and makes it the edit target.");
	dmui::ui::SameLine();
	if (Util::Button("New overlay from unsaved changes")) {
		pendingFromChanges = true;
		openNamePopup = true;
	}
	Util::AddTooltip(
		"Moves your unsaved edits out of the base preset into a new overlay.\nThe look stays the same and the preset files keep their saved values.\n"
		"Unsaved technique choices and per-weather (IgnoreWeatherSystem) toggles are discarded.");
}

void OverlayPanel::DrawNamePopup(bool& a_dirty, const Callbacks& a_callbacks)
{
	const char* title = "New overlay###OverlayName";
	if (openNamePopup) {
		pendingName.clear();
		dmui::ui::OpenPopup(title);
		openNamePopup = false;
		focusNameField = true;
	}
	// FO4: the host places modals and closes one on Escape, so there is no SetNextWindowPos and no Escape test; the
	// modal takes an open flag, which stays set here as Skyrim passes none.
	bool open = true;
	if (!dmui::ui::BeginPopupModal(title, open, false, dmui::ui::WindowFlags::kAlwaysAutoResize))
		return;

	dmui::ui::TextUnformatted("Overlay name:");
	dmui::ui::SetNextItemWidth(dmui::ui::GetFontSize() * kNameFieldWidthEm);
	// FO4: DearModdingUI's text editor takes the std::string, the focus request and reports Enter, in place of
	// imgui_stdlib's InputText, SetKeyboardFocusHere and EnterReturnsTrue.
	dmui::ui::TextEditState state{};
	static_cast<void>(dmui::ui::InputTextEditor("##name", "", pendingName,
		focusNameField ? dmui::ui::TextEditFlags::kRequestFocus : dmui::ui::TextEditFlags::kNone, pendingName.size(), state));
	focusNameField = false;
	const bool submitted = dmui::ui::HasTextEditEvent(state, dmui::ui::TextEditEvents::kSubmitted);
	const bool valid = pendingName.find_first_not_of(" \t") != std::string::npos;

	bool create = false;
	{
		const Util::DisableGuard disable(!valid);
		create = Util::SuccessButton("Create") || (submitted && valid);
	}
	if (create) {
		auto& manager = Overlays::Manager::GetSingleton();
		if (pendingFromChanges)
			a_dirty |= !manager.CreateOverlayFromChanges(pendingName, a_callbacks.revert);  // the revert cleared the flag
		else
			manager.CreateOverlay(pendingName);
		dmui::ui::CloseCurrentPopup();
	}
	dmui::ui::SameLine();
	if (Util::Button("Cancel"))
		dmui::ui::CloseCurrentPopup();
	dmui::ui::EndPopup();
}
