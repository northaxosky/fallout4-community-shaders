#include "MaterialEditor.h"

#include "Host/HostClient.h"
#include "Log.h"
#include "MaterialFile.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "RecordTable.h"

#include <DearModdingUI/Client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <span>
#include <string_view>

namespace cs::features::true_pbr
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.truepbr");

		struct Control
		{
			std::string_view key;  // of kFeatures or kParameters
			std::string_view help = {};
		};

		struct Group
		{
			const char* id;
			const char* title;
			std::span<const Control> switches;
			std::span<const Control> parameters;
			std::uint32_t shownWith = 0;  // parameters show only with this feature
			bool expanded = false;
		};

		// Switches that need no other texture; the rest are fixed at load.
		constexpr std::array kThinSwitches{
			Control{ "thinSurface", "For leaves, paper and cloth. Light shines through to the other side. Not for landscape, coat or hair materials." },
			Control{ "foliage", "Like Thin Surface, but shadows let some light through, as leaves do. Trees with subsurface use it on their own." }
		};
		constexpr std::array kGlintSwitches{ Control{ "glint" } };

		constexpr std::array kSurfaceParameters{ Control{ "displacementScale" }, Control{ "roughnessScale" }, Control{ "specularLevel" } };
		constexpr std::array kSubsurfaceParameters{
			Control{ "subsurfaceColor" },
			Control{ "subsurfaceOpacity", "How thick the surface is. 0 lets all light through, 1 blocks it. Multiplied by the subsurface texture's alpha." },
			Control{ "subsurfaceBalance", "How much light comes out on the far side of thin surfaces. The lit side keeps the rest." }
		};
		constexpr std::array kThinParameters{
			Control{ "thinSurfaceSpecularWeight", "How strongly the front reflects light. The mesh decides which side is the front." },
			Control{ "thinSurfaceBackSpecularWeight", "How strongly the back reflects light." },
			Control{ "thinSurfaceBackRoughnessScale", "How rough the back is, compared to the front." }
		};
		constexpr std::array kCoatParameters{ Control{ "coatColor" }, Control{ "coatStrength" }, Control{ "coatRoughness" }, Control{ "coatSpecularLevel" } };
		constexpr std::array kFuzzParameters{ Control{ "fuzzColor" }, Control{ "fuzzWeight" }, Control{ "fuzzRoughness", "Below 0 uses the base roughness." } };
		constexpr std::array kGlintParameters{ Control{ "screenSpaceScale" }, Control{ "logMicrofacetDensity" }, Control{ "microfacetRoughness" }, Control{ "densityRandomization" } };

		constexpr std::array kGroups{
			Group{ "true-pbr-surface", "Surface", {}, kSurfaceParameters, 0, true },
			Group{ "true-pbr-subsurface", "Subsurface", {}, kSubsurfaceParameters },
			Group{ "true-pbr-thin-surface", "Thin Surface", kThinSwitches, kThinParameters },
			Group{ "true-pbr-coat", "Coat", {}, kCoatParameters },
			Group{ "true-pbr-fuzz", "Fuzz", {}, kFuzzParameters },
			Group{ "true-pbr-glint", "Glint", kGlintSwitches, kGlintParameters, feature::kGlint }
		};

		consteval std::size_t CountControls()
		{
			std::size_t total = 0;
			for (const auto& group : kGroups) {
				for (const auto& control : group.parameters)
					total += std::ranges::count(kParameters, control.key, &PbrParameter::name);
			}
			return total;
		}
		static_assert(CountControls() == kParameters.size());

		bool EditSwitch(const Control& a_control, PbrMaterial& a_material, const PbrMaterial& a_saved)
		{
			const auto& feature = *std::ranges::find(kFeatures, a_control.key, &PbrFeature::name);
			bool enabled = (a_material.featureFlags & feature.mask) != 0;
			const auto toggled = a_material.featureFlags ^ feature.mask;
			const dmui::DisabledScope disabled{ ResolveFeatures(toggled) != toggled };
			if (!ui::EditSetting({ a_control.key, { .label = feature.label, .help = a_control.help } }, enabled, (a_saved.featureFlags & feature.mask) != 0).changed)
				return false;
			a_material.featureFlags = toggled;
			return true;
		}

		bool EditParameter(const Control& a_control, PbrMaterial& a_material, const PbrMaterial& a_saved)
		{
			const auto& parameter = *std::ranges::find(kParameters, a_control.key, &PbrParameter::name);
			const auto offset = ParameterOffset(parameter);
			const auto values = std::span(a_material.parameters).subspan(offset, parameter.count);
			const auto saved = std::span(a_saved.parameters).subspan(offset, parameter.count);
			const settings::Range<float> range{ std::isinf(parameter.min) ? -1.0f : parameter.min, std::isinf(parameter.max) ? parameter.editMax : parameter.max };
			const ui::FieldSpec spec{ a_control.key, { .label = parameter.label, .help = a_control.help, .format = "%.3f", .flags = dmui::ui::SliderFlags::kAlwaysClamp } };
			return ui::DrawField(
				spec, !std::ranges::equal(values, saved),
				[&](const char* a_label) {
					ui::EditResult result;
					for (std::size_t i = 0; i < values.size(); ++i) {
						const auto label = values.size() == 1 ? std::string(a_label) : std::format("{}{}", "RGB"[i], a_label);
						const auto edit = ui::EditControl(label.c_str(), spec, values[i], range);
						result.changed |= edit.changed;
						result.completed |= edit.completed;
					}
					return result;
				},
				[&] { std::ranges::copy(saved, values.begin()); })
			    .changed;
		}
	}

	void MaterialEditor::DrawMaterialPick()
	{
		ui::DrawActionField({ "true-pbr-material", { .label = "Material" } }, [&](const char* a_label) {
			const auto* selected = Records().Get(_selected);
			if (!dmui::ui::BeginCombo(a_label, selected ? selected->name.c_str() : "Select a material")) {
				_search.clear();
				return ui::EditResult{};
			}
			static_cast<void>(host::HostClient::Get().Client().DrawSearchInput("##true-pbr-material-search", "Search", _search));
			for (std::size_t id = 1; id <= Records().Count(); ++id) {
				const auto* record = Records().Get(static_cast<RecordId>(id));
				if (!record || !dmui::ContainsFolded(record->name, _search))
					continue;
				if (dmui::ui::Selectable(record->name.c_str(), record->id == _selected))
					_selected = record->id;
			}
			dmui::ui::EndCombo();
			return ui::EditResult{};
		});
	}

	void MaterialEditor::Draw(RecordTable& a_records)
	{
		const ui::Section section{ "true-pbr-materials", "Material Settings" };
		if (!section)
			return;
		DrawMaterialPick();
		const auto* record = Records().Get(_selected);
		if (!record)
			return;

		auto material = *a_records.Material(_selected);
		bool changed = false;
		for (const auto& group : kGroups) {
			const ui::Section fields{ group.id, group.title,
				ui::Collapsible{ .count = group.switches.size() + group.parameters.size(), .expandedByDefault = group.expanded, .framed = false } };
			if (!fields)
				continue;
			for (const auto& control : group.switches)
				changed |= EditSwitch(control, material, record->material);
			if (group.shownWith != 0 && (material.featureFlags & group.shownWith) == 0)
				continue;
			for (const auto& control : group.parameters)
				changed |= EditParameter(control, material, record->material);
		}
		if (changed)
			a_records.Edit(_selected, material);

		const dmui::DisabledScope disabled{ material == record->material };
		if (ui::DrawButtonField({ "true-pbr-save", { .label = "Save material", .help = "Writes your changes to the material file. If it came from an archive, a loose copy is made." } }, "Save"))
			Save(*record, material);
	}

	void MaterialEditor::Save(const MaterialRecord& a_record, const PbrMaterial& a_material)
	{
		auto& client = host::HostClient::Get();
		if (const auto saved = SaveMaterialFile(a_record.name, a_record.material, a_material); !saved) {
			L->error("TruePBR material '{}' was not saved: {}", a_record.name, saved.error());
			client.PostNotification(DMUI_STATUS_SEVERITY_ERROR, std::format("{}: {}", a_record.name, saved.error()), 5000, "Material not saved");
			return;
		}
		L->info("TruePBR material '{}' saved.", a_record.name);
		client.PostNotification(DMUI_STATUS_SEVERITY_SUCCESS, a_record.name, 3000, "Material saved");
		// A reparse then matches the record unless the file had newer values.
		Records().Replace(a_record.id, a_material);
	}
}
