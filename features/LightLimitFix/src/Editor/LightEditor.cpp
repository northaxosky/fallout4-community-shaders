#include "LightEditor.h"

#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "Render/FrameDispatcher.h"
#include "Sidecar/InverseSquareMath.h"
#include "Utils/StringCompare.h"
#include "Utils/UI.h"
#include "World/EditorIDs.h"
#include "World/FormKey.h"
#include "WorldView.h"

#include <DearModdingUI/UI.h>
#include <DearModdingUI/UI/Colors.h>
#include <DearModdingUI/UI/DrawList.h>

#include <RE/P/PlayerCharacter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace cs::features::light_limit_fix
{
	namespace
	{
		using dmui::ui::TableFlags;

		constexpr std::array kSourceNames{ "Native", "Derived", "TOML" };
		constexpr float kTableRows = 12.0f;

		std::string DescribeForm(RE::TESFormID a_form)
		{
			const auto name = engine::GetEditorID(RE::TESForm::GetFormByID(a_form));
			return name.empty() ? std::format("Light {:08X}", a_form) : std::string(name);
		}

		const char* SourceName(const RuntimeLightData& a_data)
		{
			return kSourceNames[static_cast<std::size_t>(a_data.source)];
		}

		bool IsInverseSquare(const RuntimeLightData& a_data)
		{
			return (a_data.shaderData.lightFlags & static_cast<std::uint32_t>(LightFlags::kInverseSquare)) != 0;
		}

		// Empty for a form without a plugin, such as a light built in a settlement.
		FormIdentity Identify(RE::TESFormID a_form)
		{
			const auto key = engine::FormKey(RE::TESForm::GetFormByID(a_form));
			const auto parsed = engine::ParseFormKey(key);
			return parsed ? FormIdentity{ std::string(parsed->second), parsed->first } : FormIdentity{};
		}

		util::Rgb ToRgb(const RE::NiColor& a_color)
		{
			// FO4: a negative light holds its color negated.
			const auto channel = [](float a_value) {
				return static_cast<std::uint8_t>(std::lround(std::clamp(std::abs(a_value), 0.0f, 1.0f) * 255.0f));
			};
			return { channel(a_color.r), channel(a_color.g), channel(a_color.b) };
		}

		// Falloff of its own ends the derivation; start from the look it had.
		void KeepDerivedLook(const RuntimeLightData& a_data, const AuthoredLight& a_shown, AuthoredLight& a_own)
		{
			if (!a_data.derived || a_shown.SetsFalloff() || !a_own.SetsFalloff() || !a_own.inverseSquare.value_or(true))
				return;
			a_own.inverseSquare = true;
			a_own.size = a_own.size.value_or(a_data.size);
			a_own.fade = a_shown.fade.value_or(a_data.created.fade) * a_data.intensityScale;
		}
	}

	void LightEditor::DrawView(bool a_inWindow)
	{
		if (a_inWindow)
			ui::EditSetting({ "llf-editor-markers", { .label = "Show Light Markers", .help = "Marks every loaded light on screen, also behind walls. Click the game to pick the nearest one." } }, _showMarkers, true);
		ui::EditSetting({ "llf-editor-hide-regular", { .label = "Hide Regular Lights", .help = "Turns off every light without inverse square falloff until you quit or switch this off." } }, _view.hideRegular, false);
		ui::EditSetting({ "llf-editor-hide-isl", { .label = "Hide Inverse Square Lights", .help = "Turns off every light with inverse square falloff until you quit or switch this off." } }, _view.hideInverseSquare, false);
	}

	void LightEditor::DrawMarkers(const cs_editor::WorldView& a_view, const std::vector<TrackedLight>& a_lights)
	{
		const auto list = dmui::ui::BackgroundDrawList();
		const float radius = dmui::ui::GetFontSize() * 0.3f;
		constexpr dmui::ui::Color32 outline = 0x000000FF;
		const auto accent = dmui::ui::GetColorU32(&DMUI_ThemeColors::accent);
		float nearest = std::numeric_limits<float>::max();
		for (const auto& light : a_lights) {
			const auto at = a_view.Project(light.position);
			if (!at)
				continue;
			const Selection row{ light.data.formID, light.data.referenceID };
			const auto color = ToRgb(light.data.native.color);
			if (row == _drawn)
				list.AddCircleFilled(*at, radius * 2.2f, accent);
			list.AddCircleFilled(*at, radius * 1.4f, outline);
			list.AddCircleFilled(*at, radius, dmui::ui::ColorConvertFloat4ToU32({ color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f }));
			if (!a_view.click)
				continue;
			const float distance = std::hypot(at->x - a_view.click->x, at->y - a_view.click->y);
			if (distance < nearest) {
				nearest = distance;
				_selected = row;
			}
		}
	}

	void LightEditor::DrawTable(const std::vector<TrackedLight>& a_lights)
	{
		enum Column
		{
			kName,
			kForm,
			kDistance,
			kShadow,
			kSource
		};
		const float rowHeight = dmui::ui::GetTextLineHeightWithSpacing();
		if (!dmui::ui::BeginTable("llf-editor-lights", 5,
				TableFlags::kRowBg | TableFlags::kScrollY | TableFlags::kSortable | TableFlags::kSizingStretchProp | TableFlags::kBordersInnerV,
				{ 0.0f, rowHeight * kTableRows }))
			return;
		using dmui::ui::TableColumnFlags;
		dmui::ui::TableSetupScrollFreeze(0, 1);
		dmui::ui::TableSetupColumn("Name", TableColumnFlags::kNone, 4.0f);
		dmui::ui::TableSetupColumn("Form ID", TableColumnFlags::kNone, 1.5f);
		dmui::ui::TableSetupColumn("Distance", TableColumnFlags::kDefaultSort, 1.5f);
		dmui::ui::TableSetupColumn("Shadow", TableColumnFlags::kNone, 1.0f);
		dmui::ui::TableSetupColumn("Source", TableColumnFlags::kNone, 1.2f);
		dmui::ui::TableHeadersRow();

		struct Row
		{
			const TrackedLight* light;
			std::string name;
			float distance;
		};
		const auto* player = RE::PlayerCharacter::GetSingleton();
		const RE::NiPoint3 origin = player ? RE::NiPoint3(player->data.location) : RE::NiPoint3{};
		std::vector<Row> rows;
		rows.reserve(a_lights.size());
		for (const auto& light : a_lights)
			rows.push_back({ &light, DescribeForm(light.data.formID), origin.GetDistance(light.position) });
		const auto by = [](auto a_key) {
			return Util::TableRowSortFunc<Row>([a_key](const Row& a_a, const Row& a_b, bool a_ascending) {
				return a_ascending ? a_key(a_a) < a_key(a_b) : a_key(a_b) < a_key(a_a);
			});
		};
		Util::SortTableRows(rows, Util::ReadTableSortSpec(kDistance),
			{ by([](const Row& a_row) { return std::string_view(a_row.name); }),
				by([](const Row& a_row) { return a_row.light->data.formID; }),
				by([](const Row& a_row) { return a_row.distance; }),
				by([](const Row& a_row) { return a_row.light->data.shadowCaster; }),
				by([](const Row& a_row) { return a_row.light->data.source; }) });

		dmui::ui::ListClipper clipper;
		clipper.Begin(static_cast<int>(rows.size()), rowHeight);
		while (clipper.Step()) {
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
				const auto& [light, name, distance] = rows[static_cast<std::size_t>(i)];
				const Selection row{ light->data.formID, light->data.referenceID };
				dmui::ui::TableNextRow();
				(void)dmui::ui::TableNextColumn();
				if (dmui::ui::Selectable(std::format("{}##{}", name, static_cast<const void*>(light->light)).c_str(), row == _selected, dmui::ui::SelectableFlags::kSpanAllColumns))
					_selected = row;
				if (dmui::ui::IsItemHovered())
					_view.blinking = light->light;
				(void)dmui::ui::TableNextColumn();
				dmui::ui::Text("%08X", light->data.formID);
				(void)dmui::ui::TableNextColumn();
				dmui::ui::Text("%.0f", distance);
				(void)dmui::ui::TableNextColumn();
				dmui::ui::TextUnformatted(light->data.shadowCaster ? "Yes" : "");
				(void)dmui::ui::TableNextColumn();
				dmui::ui::TextUnformatted(SourceName(light->data));
			}
		}
		clipper.End();
		dmui::ui::EndTable();
	}

	LightDefinition LightEditor::DrawScope(const TrackedLight& a_light)
	{
		const auto placed = Identify(a_light.data.referenceID);
		const auto form = Identify(a_light.data.formID);
		if (placed.plugin.empty() && form.plugin.empty()) {
			dmui::ui::TextDisabled("This light comes from no plugin, so nothing can name it in a file.");
			return {};
		}
		const std::array options{
			dmui::ChoiceOption<bool>{ false, "This placed light", "placed", !placed.plugin.empty() },
			dmui::ChoiceOption<bool>{ true, "Every light of this form", "form", !form.plugin.empty() }
		};
		const bool wholeForm = placed.plugin.empty() || (_wholeForm && !form.plugin.empty());
		if (const auto pick = ui::PickChoice<bool>({ "llf-editor-scope", { .label = "Applies to", .help = "Values of a placed light win over the values of its form. A light built in a settlement has no plugin, so it offers only the form." } }, wholeForm, options))
			_wholeForm = *pick;
		return { wholeForm ? form : placed, !wholeForm, {} };
	}

	bool LightEditor::DrawFields(const TrackedLight& a_light, bool a_placed, const AuthoredLight& a_shown, AuthoredLight& a_own)
	{
		const auto& data = a_light.data;
		// A derived light shows the values it was given.
		const auto& falloff = a_shown.SetsFalloff() ? a_shown : data.authored;
		const bool inverse = falloff.inverseSquare.value_or(false);
		bool completed = false;
		const auto row = [&](const ui::FieldSpec& a_spec, auto& a_value, const auto& a_current, auto a_draw) {
			auto value = a_current;
			bool reset = false;
			const auto edit = ui::DrawField(
				a_spec, a_value.has_value(), [&](const char* a_label) { return a_draw(a_label, value); }, [&] { a_value.reset(); reset = true; });
			if (edit.changed && !reset)
				a_value = value;
			completed |= edit.completed;
		};
		const auto slider = [&](const ui::FieldSpec& a_spec, std::optional<float>& a_value, float a_current, settings::Range<float> a_range, bool a_enabled = true) {
			row(a_spec, a_value, a_current, [&](const char* a_label, float& a_edited) {
				const dmui::DisabledScope disabled{ !a_enabled };
				return ui::EditControl(a_label, a_spec, a_edited, a_range);
			});
		};
		const auto toggle = [&](const ui::FieldSpec& a_spec, std::optional<bool>& a_value, bool a_current) {
			row(a_spec, a_value, a_current, [&](const char* a_label, bool& a_edited) { return ui::EditControl(a_label, a_spec, a_edited, {}); });
		};

		row({ "llf-editor-color", { .label = "Color" } }, a_own.color, a_shown.color.value_or(ToRgb(data.native.color)),
			[](const char* a_label, util::Rgb& a_edited) { return ui::EditColor(a_label, a_edited); });
		slider({ "llf-editor-fade", { .label = "Intensity", .help = "Replaces the light's fade. A flickering light flickers around this value.", .format = "%.2f", .flags = dmui::ui::SliderFlags::kLogarithmic } },
			a_own.fade, a_shown.fade.value_or(data.created.fade), { 0.0f, 20.0f });
		slider({ "llf-editor-radius", { .label = "Radius", .help = "In game units. An inverse square light computes its radius from intensity, size and cutoff.", .format = "%.0f" } },
			a_own.radius, inverse ? data.shaderData.radius : a_shown.radius.value_or(data.native.radius), { 1.0f, 4096.0f }, !inverse);
		if (a_placed) {
			const ui::FieldSpec spec{ "llf-editor-offset", { .label = "Position Offset", .help = "Moves the light, in game units along its own axes. The placed object stays where it is." } };
			row(spec, a_own.offset, a_shown.offset.value_or(settings::Float3{}),
				[&](const char* a_label, settings::Float3& a_edited) { return ui::EditControl(a_label, spec, a_edited, {}); });
		}
		toggle({ "llf-editor-inverse-square", { .label = "Inverse Square" } }, a_own.inverseSquare, inverse);
		slider({ "llf-editor-size", { .label = "Source Size", .help = "In meters. A larger source is softer close up.", .format = "%.2f" } },
			a_own.size, falloff.size.value_or(kDefaultSize), { 0.01f, 10.0f }, inverse);
		slider({ "llf-editor-cutoff", { .label = "Cutoff", .help = "The light ends where its intensity falls to this. 1 uses 0.05, or 0.022 for a shadow light.", .format = "%.3f" } },
			a_own.cutoff, falloff.cutoff.value_or(1.0f), { kMinCutoff, 1.0f }, inverse);
		toggle({ "llf-editor-linear", { .label = "Linear Color" } }, a_own.linear, falloff.linear.value_or(false));

		const auto current = a_shown.flags.value_or(data.formFlags & (kNegativeFlag | kAnimatedFlags));
		const auto flag = [&](const ui::FieldSpec& a_spec, std::uint32_t a_bit) {
			row(a_spec, a_own.flags, current, [&](const char* a_label, std::uint32_t& a_edited) {
				bool on = (a_edited & a_bit) != 0;
				const auto edit = ui::EditControl(a_label, a_spec, on, {});
				if (edit.changed)
					a_edited ^= a_bit;
				return edit;
			});
		};
		flag({ "llf-editor-negative", { .label = "Negative", .help = "The light darkens. Reset returns all four flags of the light." } }, kNegativeFlag);
		flag({ "llf-editor-flicker", { .label = "Flicker", .help = "Uses the period and amplitudes of the light's form, so a form without them shows no change." } }, kAuthoredFlags[1].bit);
		flag({ "llf-editor-pulse", { .label = "Pulse", .help = "As flicker, but smooth. Flicker wins when both are on." } }, kAuthoredFlags[2].bit);
		flag({ "llf-editor-pulse-slow", { .label = "Slow Pulse", .help = "The engine draws it as Pulse; the period of the form sets the speed." } }, kAuthoredFlags[3].bit);
		return completed;
	}

	void LightEditor::DrawSelected(const TrackedLight& a_light)
	{
		const auto& data = a_light.data;
		const auto name = DescribeForm(data.formID);
		dmui::ui::Text("%s", name.c_str());
		dmui::ui::TextDisabled("Form %08X, reference %08X, %s", data.formID, data.referenceID, SourceName(data));
		auto target = DrawScope(a_light);
		if (target.identity.plugin.empty())
			return;

		auto definitions = _edits.Get();
		// The last entry of one light wins, as it does when the file loads.
		const auto found = std::ranges::find_last_if(definitions, [&](const LightDefinition& a_definition) {
			return a_definition.reference == target.reference && a_definition.identity.formID == target.identity.formID &&
			       util::EqualsIgnoreCase(a_definition.identity.plugin, target.identity.plugin);
		}).begin();
		const auto before = found != definitions.end() ? found->data : AuthoredLight{};
		const auto shown = GetAuthoredLight(data.formID, target.reference ? data.referenceID : 0);
		target.data = before;
		const bool completed = DrawFields(a_light, target.reference, shown, target.data);
		if (target.data != before) {
			KeepDerivedLook(data, shown, target.data);
			if (found == definitions.end())
				definitions.push_back(std::move(target));
			else if (target.data == AuthoredLight{})
				definitions.erase(found);
			else
				found->data = target.data;
			render::PostToFrame([this, definitions = std::move(definitions), label = "Light " + name] { _edits.Preview(definitions, label); });
		}
		if (completed)
			PostCommit();
	}

	void LightEditor::PostCommit()
	{
		render::PostToFrame([this] { _edits.Commit(); });
	}

	void LightEditor::Draw()
	{
		const auto view = cs_editor::GetWorldView();
		if (const ui::Section section{ "llf-editor-view", "View" }; section)
			DrawView(view.has_value());
		_view.blinking = nullptr;
		const auto lights = GetTrackedLights();
		if (view && _showMarkers)
			DrawMarkers(*view, lights);
		if (const ui::Section section{ "llf-editor-table", "Loaded Lights" }; section) {
			if (lights.empty())
				dmui::ui::TextDisabled("No light is loaded. Load a game first.");
			else
				DrawTable(lights);
		}
		SetLightView(_view);

		const auto selected = std::ranges::find_if(lights, [&](const TrackedLight& a_light) {
			return _selected == Selection{ a_light.data.formID, a_light.data.referenceID };
		});
		// A held edit gets no release once its rows are gone.
		const auto drawn = selected == lights.end() ? Selection{} : _selected;
		if (std::exchange(_drawn, drawn) != drawn)
			PostCommit();
		if (selected == lights.end())
			return;
		if (const ui::Section section{ "llf-editor-selected", "Selected Light" }; section) {
			if (_edits.Error().empty()) {
				// An active text box must not carry over to another light.
				dmui::ui::PushID(std::format("{:08X}{:08X}", drawn.form, drawn.reference).c_str());
				DrawSelected(*selected);
				dmui::ui::PopID();
			} else
				dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "Fix or delete this file, then restart: %s", _edits.Error().c_str());
		}
	}
}
