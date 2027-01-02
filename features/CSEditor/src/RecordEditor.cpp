#include "RecordEditor.h"

#include "Menu/SettingWidgets.h"
#include "RecordPicker.h"
#include "World/EditorIDs.h"
#include "World/FormKey.h"
#include "World/Forms/FormEdits.h"
#include "World/Location.h"
#include "World/Sky.h"

#include "RE/B/BGSLightingTemplate.h"
#include "RE/S/Sky.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>

namespace cs::features::cs_editor
{
	namespace
	{
		struct Target
		{
			const char* key;
			const char* label;
			const forms::FormType& (*type)();
			// The record in use now; without it the player picks one.
			RE::TESForm* (*current)() = nullptr;
		};

		RE::TESForm* CurrentWeather()
		{
			const auto* sky = RE::Sky::GetSingleton();
			return sky ? sky->currentWeather : nullptr;
		}

		RE::TESForm* CurrentCell()
		{
			return engine::GetWhereabouts().cell;
		}

		RE::TESForm* CurrentCellTemplate()
		{
			const auto* cell = engine::GetWhereabouts().cell;
			return cell ? cell->lightingTemplate : nullptr;
		}

		RE::TESForm* CurrentRoomTemplate()
		{
			auto* sky = RE::Sky::GetSingleton();
			return sky ? sky->GetCurrentRoomLightingTemplate() : nullptr;
		}

		constexpr std::array kTargets{
			Target{ "current-weather", "Current Weather", &forms::Weathers, &CurrentWeather },
			Target{ "weather", "Any Weather", &forms::Weathers },
			Target{ "current-cell", "Current Cell", &forms::Cells, &CurrentCell },
			Target{ "cell-template", "Current Cell Template", &forms::LightingTemplates, &CurrentCellTemplate },
			Target{ "room-template", "Current Room Template", &forms::LightingTemplates, &CurrentRoomTemplate },
			Target{ "template", "Any Lighting Template", &forms::LightingTemplates },
			Target{ "precipitation", "Precipitation", &forms::Precipitation }
		};

		// Every record of the type that has values, with a mark on edited ones.
		RecordChoices ChoicesOf(const forms::FormType& a_type)
		{
			return {
				.records = [&a_type] {
					auto records = engine::GetRecords(a_type.formType);
					std::erase_if(records, [&](RE::TESForm* a_form) { return !forms::FormEdits::Get().Open(a_type, *a_form); });
					return records; },
				.placeholder = "Pick a record",
				.edited = [&a_type](const RE::TESForm& a_form) {
					const auto record = forms::FormEdits::Get().Open(a_type, const_cast<RE::TESForm&>(a_form));
					return record && record->HasEdits(); }
			};
		}

		// How many weathers use the record, for a type that weathers link to.
		void DrawSharing(const forms::FormType& a_type, const std::string& a_key)
		{
			const auto& fields = forms::Weathers().fields;
			const auto link = std::ranges::find(fields, a_type.formType, &forms::FormField::linkType);
			if (link == fields.end())
				return;
			const auto count = std::ranges::count_if(engine::GetRecords(forms::Weathers().formType), [&](const RE::TESForm* a_weather) {
				return std::get<std::string>(link->get(*a_weather)) == a_key;
			});
			ui::Text(count == 1 ? "Used by 1 weather." : std::format("Shared by {} weathers.", count), { .tone = ui::Tone::kDisabled });
		}

		ui::Edit DrawColor(const std::string& a_id, std::string& a_text)
		{
			auto color = util::ParseHexColor(a_text).value_or(util::Rgb{});
			const auto edit = ui::EditColor(a_id, color);
			if (edit.changed)
				a_text = util::FormatHexColor(color);
			return edit;
		}

		// One column per time of day.
		ui::Edit DrawTimes(const std::string& a_id, bool a_header, settings::StringList& a_colors)
		{
			ui::Edit result;
			std::array<ui::Column, settings::kTimes> columns;
			std::ranges::transform(forms::kTimeNames, columns.begin(), [](std::string_view a_name) { return ui::Column{ .label = a_name.data() }; });
			const ui::Table table{ "times", { .noHeader = !a_header, .columns = columns } };
			for (std::size_t i = 0; table && i < settings::kTimes; ++i) {
				table.Next();
				const auto edit = DrawColor(std::format("{}-{}", a_id, i), a_colors[i]);
				result.changed |= edit.changed;
				result.completed |= edit.completed;
			}
			return result;
		}

		ui::Edit DrawValue(const std::string& a_id, const forms::FormField& a_field, settings::Value& a_value, bool a_header)
		{
			if (a_field.byTime)
				return DrawTimes(a_id, a_header, std::get<settings::StringList>(a_value));
			return a_field.look == forms::Look::kColor ? DrawColor(a_id, std::get<std::string>(a_value)) : ui::EditValue(a_field.view, a_value);
		}
	}

	RE::TESForm* RecordEditor::DrawTarget()
	{
		std::vector<ui::Option<std::size_t>> options;
		for (std::size_t i = 0; i < kTargets.size(); ++i)
			options.push_back({ i, kTargets[i].label });
		ui::PickChoice<std::size_t>({ "cs-editor-records-target", { .label = "Edit" } }, _target, options);

		const auto& target = kTargets[_target];
		if (target.current) {
			auto* form = target.current();
			if (form)
				ui::DrawTextField({ "cs-editor-records-editing", { .label = "Editing" } }, engine::DescribeForm(form));
			if (form && target.type != &forms::Weathers) {
				// FO4: some interiors take their lighting from the weather.
				if (engine::IsFullSky())
					ui::Text("The weather lights this cell. Edit Current Weather instead.", { .tone = ui::Tone::kDisabled, .wrap = true });
				// FO4: a room's own template replaces the lighting of its cell.
				else if (const auto* room = CurrentRoomTemplate(); room && form != room)
					ui::Text("This room uses its own template. Edit Current Room Template.", { .tone = ui::Tone::kDisabled, .wrap = true });
			}
			return form;
		}
		auto& picked = _picked[_target];
		ui::DrawActionField({ "cs-editor-records-record", { .label = "Record" } }, [&] {
			if (const auto pick = PickRecord("cs-editor-records-record", engine::LookupFormKey(picked), ChoicesOf(target.type())))
				picked = engine::FormKey(*pick);
		});
		return engine::LookupFormKey(picked);
	}

	ui::Edit RecordEditor::DrawLink(const std::string& a_id, const forms::FormField& a_field, std::string& a_key)
	{
		auto* linked = engine::LookupFormKey(a_key);
		const auto target = std::ranges::find_if(kTargets, [&](const Target& a_target) { return !a_target.current && a_target.type().formType == a_field.linkType; });
		const ui::Layout row{ "link", { ui::Fill(), ui::Fit() } };
		if (!row)
			return {};
		row.Next();
		const auto pick = PickRecord(a_id, linked,
			{ .records = [&] { return engine::GetRecords(a_field.linkType); }, .placeholder = a_key.empty() || linked ? "None" : a_key + " (missing)", .optional = true });
		if (pick)
			a_key = engine::FormKey(*pick);
		if (target != kTargets.end()) {
			row.Next();
			if (ui::Button({ .label = "Edit", .enabled = linked != nullptr })) {
				_target = static_cast<std::size_t>(target - kTargets.begin());
				_picked[_target] = a_key;
			}
		}
		return { pick.has_value(), pick.has_value() };
	}

	bool RecordEditor::DrawRow(const forms::FormType& a_type, forms::FormRecord& a_record, const forms::FormField& a_field, bool a_covered, bool a_header, ui::EditSession& a_edits)
	{
		const auto id = std::format("cs-editor-records-{}-{}", a_record.GetKey(), a_field.view.key);
		auto value = a_record.Get(a_field);
		bool drawn = false;
		const auto draw = [&] {
			drawn = true;
			const ui::Disabled disabled{ a_covered };
			return a_field.look == forms::Look::kLink ? DrawLink(id, a_field, std::get<std::string>(value)) : DrawValue(id, a_field, value, a_header);
		};
		const ui::FieldSpec spec{ id, { .label = a_field.view.description, .help = a_field.view.help } };
		const auto edit = ui::DrawField(spec, a_record.IsOwn(a_field), draw, [&] { value = a_record.GetInherited(a_field); });
		if (drawn) {
			a_edits.Update(
				id, edit, [&](std::string& a_error) { return a_record.Preview(a_field, value, a_error); },
				[&a_type] { return forms::FormEdits::Get().Commit(a_type); });
		}
		return drawn;
	}

	void RecordEditor::DrawRecord(const forms::FormType& a_type, forms::FormRecord& a_record, RE::TESForm& a_form, ui::EditSession& a_edits)
	{
		DrawSharing(a_type, a_record.GetKey());
		{
			const ui::Disabled disabled{ !a_record.HasEdits() };
			bool enabled = a_record.IsEnabled();
			if (ui::EditSetting({ "cs-editor-records-enabled", { .label = "Use the edits", .help = "Turn off to compare. Your edits stay saved." } }, enabled, true).changed)
				ui::EditSession::Report(a_record.SetEnabled(enabled));
		}
		ui::DrawActionField({ "cs-editor-records-copy", { .label = "Copy from", .help = "Copies all values from another record." } }, [&] {
			if (const auto source = PickRecord("cs-editor-records-copy", nullptr, ChoicesOf(a_type)); source && *source != &a_form)
				ui::EditSession::Report(a_record.CopyFrom(**source));
		});
		if (ui::DrawButtonField({ "cs-editor-records-reset", { .label = "Reset record", .help = "Removes your edits. Preset edits stay." } }, "Reset", a_record.IsOwn()))
			ui::EditSession::Report(a_record.Reset());

		for (const auto rows : a_type.fields | std::views::chunk_by([](const forms::FormField& a_a, const forms::FormField& a_b) { return a_a.group == a_b.group; })) {
			const auto& first = rows.front();
			const auto own = std::ranges::count_if(rows, [&](const forms::FormField& a_field) { return a_record.IsOwn(a_field); });
			const auto& title = first.group.empty() ? a_type.name : first.group;
			const ui::Section section{ std::format("cs-editor-records-{}-{}", a_type.section, title),
				{ .title = title, .count = static_cast<std::uint32_t>(own), .collapsible = true, .collapsed = !first.group.empty() } };
			if (!section)
				continue;
			const bool covered = first.coversGroup && std::get<bool>(a_record.Get(first));
			bool header = true;
			for (const auto& field : rows) {
				const bool drawn = DrawRow(a_type, a_record, field, covered && !field.coversGroup, header && field.byTime, a_edits);
				header &= !(drawn && field.byTime);
				if (covered && field.coversGroup)
					ui::Text("The template sets these values.", { .tone = ui::Tone::kDisabled });
			}
		}
	}

	void RecordEditor::Draw(ui::EditSession& a_edits)
	{
		const ui::Section section{ "cs-editor-records", { .title = "Records" } };
		if (!section)
			return;
		auto* form = DrawTarget();
		// DrawTarget can change the target.
		const auto& type = kTargets[_target].type();
		auto record = form ? forms::FormEdits::Get().Open(type, *form) : std::nullopt;
		if (record)
			DrawRecord(type, *record, *form, a_edits);
		else
			ui::Text("Nothing to edit here.", { .tone = ui::Tone::kDisabled });
	}
}
