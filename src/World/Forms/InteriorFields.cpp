#include "World/Forms/FormField.h"

#include "RE/B/BGSLightingTemplate.h"
#include "RE/I/INTERIOR_DATA.h"
#include "RE/T/TESObjectCELL.h"

namespace cs::forms
{
	namespace
	{
		using Cell = RE::TESObjectCELL;
		using Template = RE::BGSLightingTemplate;
		using Data = RE::INTERIOR_DATA;
		using Directions = RE::BGSDirectionalAmbientLightingColors;

		constexpr settings::Range<float> kPositive{ 0.0f };
		constexpr settings::Range<float> kUnit{ 0.0f, 1.0f };
		constexpr settings::Range<float> kFactor{ 0.0f, 10.0f };
		constexpr settings::Range<float> kDistance{ 0.0f, 163840.0f };
		constexpr settings::Range<float> kHeight{ -50000.0f, 50000.0f };

		Data& DataOf(Cell& a_cell) { return *a_cell.cellData.interior; }
		Data& DataOf(Template& a_template) { return a_template.data; }
		Directions& DirectionsOf(Cell& a_cell) { return DataOf(a_cell).directionalAmbientLightingColors; }
		// The engine never reads the copy inside data.
		Directions& DirectionsOf(Template& a_template) { return a_template.directionalAmbientLightingColors; }

		template <class Form>
		std::vector<FormField> InteriorRows()
		{
			using Row = Rows<Form>;
			std::vector<FormField> fields;
			// Each group is what one inheritance bit of a cell covers.
			const auto add = [&](std::string_view a_group, [[maybe_unused]] const std::string& a_key, [[maybe_unused]] std::uint32_t a_inheritBit, std::vector<FormField> a_rows) {
				if constexpr (std::same_as<Form, Cell>) {
					auto inherit = Row::Toggle({ a_key + "_from_template", "From Template", "Takes this group from the cell's lighting template." }, [](Form& a_form) -> auto& { return DataOf(a_form).lightingTemplateInheritanceFlags; }, 1u << a_inheritBit);
					inherit.coversGroup = true;
					a_rows.insert(a_rows.begin(), std::move(inherit));
				}
				AddGroup(fields, a_group, std::move(a_rows));
			};
			const auto color = [](std::string a_key, std::string a_label, std::uint32_t Data::* a_member) {
				return Row::Color({ std::move(a_key), std::move(a_label) }, [a_member](Form& a_form) -> auto& { return DataOf(a_form).*a_member; });
			};
			const auto direction = [](std::string a_key, std::string a_label, Directions::ColorIndex a_index) {
				return Row::Color({ std::move(a_key), std::move(a_label) }, [a_index](Form& a_form) -> auto& { return DirectionsOf(a_form).colorValues[std::to_underlying(a_index)]; });
			};
			const auto number = [](std::string a_key, std::string a_label, float Data::* a_member, settings::Range<float> a_edit, settings::Range<float> a_accepted = {}) {
				return Row::Number({ std::move(a_key), std::move(a_label) }, [a_member](Form& a_form) -> auto& { return DataOf(a_form).*a_member; }, a_edit, a_accepted);
			};
			const auto angle = [](std::string a_key, std::string a_label, std::uint32_t Data::* a_member) {
				return Row::template Integer<std::int32_t>({ std::move(a_key), std::move(a_label), "Degrees." }, [a_member](Form& a_form) -> auto& { return DataOf(a_form).*a_member; }, { 0, 360 }, { -360, 360 });
			};

			add("Ambient", "ambient", 0,
				{ color("ambient", "Ambient", &Data::ambient),
					direction("ambient_x_pos", "Ambient X+", Directions::ColorIndex::kXPos),
					direction("ambient_x_neg", "Ambient X-", Directions::ColorIndex::kXNeg),
					direction("ambient_y_pos", "Ambient Y+", Directions::ColorIndex::kYPos),
					direction("ambient_y_neg", "Ambient Y-", Directions::ColorIndex::kYNeg),
					direction("ambient_z_pos", "Ambient Z+", Directions::ColorIndex::kZPos),
					direction("ambient_z_neg", "Ambient Z-", Directions::ColorIndex::kZNeg),
					direction("ambient_specular", "Ambient Specular", Directions::ColorIndex::kSpecularTint),
					Row::Number({ "ambient_fresnel", "Fresnel Power" }, [](Form& a_form) -> auto& { return DirectionsOf(a_form).fresnelPower; }, kFactor, kPositive) });
			add("Directional Color", "directional", 1, { color("directional", "Directional", &Data::directional) });
			add("Directional Rotation", "directional_rotation", 5,
				{ angle("directional_rotation_xy", "XY Rotation", &Data::directionalXY),
					angle("directional_rotation_z", "Z Rotation", &Data::directionalZ) });
			add("Fog Colors and Heights", "fog_color", 2,
				{ color("fog_near_color", "Near Color", &Data::fogColorNear),
					color("fog_far_color", "Far Color", &Data::fogColorFar),
					color("fog_high_near_color", "High Near Color", &Data::fogColorHighNear),
					color("fog_high_far_color", "High Far Color", &Data::fogColorHighFar),
					number("fog_near_color_scale", "Near Color Scale", &Data::fogNearColorScale, kFactor, kPositive),
					number("fog_far_color_scale", "Far Color Scale", &Data::fogFarColorScale, kFactor, kPositive),
					number("fog_high_near_color_scale", "High Near Color Scale", &Data::fogHighNearColorScale, kFactor, kPositive),
					number("fog_high_far_color_scale", "High Far Color Scale", &Data::fogHighFarColorScale, kFactor, kPositive),
					number("fog_high_density_scale", "High Density Scale", &Data::fogHighDensityScale, kFactor, kPositive),
					number("fog_height_mid", "Near Height Middle", &Data::fogHeightMid, kHeight),
					number("fog_height_range", "Near Height Range", &Data::fogHeightRange, kDistance),
					number("fog_far_height_mid", "Far Height Middle", &Data::fogFarHeightMid, kHeight),
					number("fog_far_height_range", "Far Height Range", &Data::fogFarHeightRange, kDistance) });
			add("Fog Near", "fog_near", 3, { number("fog_near", "Near", &Data::fogNear, kDistance) });
			add("Fog Far", "fog_far", 4, { number("fog_far", "Far", &Data::fogFar, kDistance) });
			add("Fog Power", "fog_power", 8, { number("fog_power", "Power", &Data::fogPower, kFactor, kPositive) });
			add("Fog Clamp", "fog_clamp", 9, { number("fog_clamp", "Clamp", &Data::fogClamp, kUnit, kUnit) });
			add("Clip Distance", "clip_distance", 7, { number("clip_distance", "Clip Distance", &Data::clipDist, kDistance, kPositive) });
			return fields;
		}
	}

	const FormType& Cells()
	{
		static const FormType type{
			.section = "cells",
			.name = "Cell Lighting",
			.formType = Cell::FORM_ID,
			.fields = InteriorRows<Cell>(),
			.hasValues = [](const RE::TESForm& a_form) {
				const auto& cell = static_cast<const Cell&>(a_form);
				return cell.IsInterior() && cell.cellData.interior;
			}
		};
		return type;
	}

	const FormType& LightingTemplates()
	{
		static const FormType type{
			.section = "lighting_templates",
			.name = "Lighting Template",
			.formType = Template::FORM_ID,
			.fields = InteriorRows<Template>()
		};
		return type;
	}
}
