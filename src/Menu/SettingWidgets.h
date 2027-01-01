#pragma once

#include "Menu/SettingField.h"
#include "Settings/SettingsSchema.h"
#include "Utils/HexColor.h"

#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

namespace cs::ui
{
	namespace detail
	{
		template <class T>
		inline constexpr bool kIsFloatArray = std::same_as<T, settings::Float2> || std::same_as<T, settings::Color4>;

		// A range without limits draws a typed input in place of a slider.
		template <class T>
		NumericOptions<T> NumericFor(const FieldPresentation& a_look, const settings::Range<T>& a_edit)
		{
			NumericOptions<T> options{ .format = a_look.format, .clamp = a_look.clamp, .logarithmic = a_look.logarithmic };
			if (std::unsigned_integral<T> || a_edit.min > std::numeric_limits<T>::lowest())
				options.min = a_edit.min;
			if (a_edit.max < std::numeric_limits<T>::max())
				options.max = a_edit.max;
			return options;
		}
	}

	// A swatch that opens the color popup, as wide as its cell.
	Edit EditColor(const std::string& a_id, util::Rgb& a_rgb);
	// The same for channels from 0 to 1.
	Edit EditColor(const std::string& a_id, settings::Float3& a_color);
	// Where the popup's favorites and recent colors are saved.
	settings::Section ColorPaletteSection();

	// The control alone, for custom field bodies; the field supplies the label.
	template <class T>
	Edit EditControl(const FieldSpec& a_spec, T& a_value, const settings::Range<T>& a_edit)
	{
		if constexpr (std::same_as<T, settings::StringList>) {
			return StringList("value", a_value, { .addHint = "Add" });
		} else if constexpr (std::same_as<T, settings::Float3>) {
			if (a_spec.numericVector)
				return Vector("value", a_value, { .format = a_spec.look.format });
			return EditColor(std::string(a_spec.id), a_value);
		} else if constexpr (detail::kIsFloatArray<T>) {
			return Vector("value", a_value, { .format = a_spec.look.format });
		} else if constexpr (std::same_as<T, std::string>) {
			// The library's buffer must outlive the frame.
			static std::unordered_map<std::string, dmui::TextInputValue> buffers;
			auto& text = buffers[std::string(a_spec.id)];
			if (text.Text() != a_value)
				text.Replace(a_value);
			const auto edit = TextInput("value", text);
			if (edit.changed)
				a_value = text.Text();
			return edit;
		} else if constexpr (std::same_as<T, bool>) {
			return Toggle("value", a_value);
		} else {
			if constexpr (std::unsigned_integral<T>) {
				if (a_edit.min == 0 && a_edit.max == 1) {
					bool enabled = a_value != 0;
					const auto edit = Toggle("value", enabled);
					if (edit.changed)
						a_value = enabled ? 1 : 0;
					return edit;
				}
			}
			auto options = detail::NumericFor(a_spec.look, a_edit);
			if constexpr (std::floating_point<T>) {
				const T scale = static_cast<T>(a_spec.look.scale);
				T shown = a_value * scale;
				options.min.value *= scale;
				options.max.value *= scale;
				const auto edit = Numeric("value", shown, options);
				if (edit.changed)
					a_value = shown / scale;
				return edit;
			} else {
				return Numeric("value", a_value, options);
			}
		}
	}

	// The slider bounds of a described field.
	template <class T>
	settings::Range<T> EditRange(const settings::FieldView& a_field)
	{
		const auto& min = a_field.editMinimum ? a_field.editMinimum : a_field.minimum;
		const auto& max = a_field.editMaximum ? a_field.editMaximum : a_field.maximum;
		settings::Range<T> range;
		if (min && std::holds_alternative<T>(*min))
			range.min = std::get<T>(*min);
		if (max && std::holds_alternative<T>(*max))
			range.max = std::get<T>(*max);
		return range;
	}

	// The control of a described number, toggle or vector.
	inline Edit EditValue(const settings::FieldView& a_field, settings::Value& a_value)
	{
		const FieldSpec spec{ .id = a_field.key, .numericVector = a_field.numericVector };
		return std::visit([&](auto& a_v) -> Edit {
			using T = std::remove_cvref_t<decltype(a_v)>;
			if constexpr (std::same_as<T, std::string> || std::same_as<T, settings::Float2> || std::same_as<T, settings::Float8> || std::same_as<T, settings::StringList>) {
				Text("Not editable here", { .tone = Tone::kDisabled });
				return {};
			} else {
				return EditControl(spec, a_v, EditRange<T>(a_field));
			}
		},
			a_value);
	}

	// One value as a field row with a Reset to a_default; a_edit bounds sliders.
	template <class T>
	Edit EditSetting(const FieldSpec& a_spec, T& a_value, const T& a_default, const settings::Range<T>& a_edit = {})
	{
		return DrawField(
			a_spec, a_value != a_default,
			[&] { return EditControl(a_spec, a_value, a_edit); },
			[&] { a_value = a_default; });
	}

	// A checkbox field row without a Reset.
	inline Edit PickToggle(const FieldSpec& a_spec, bool& a_value)
	{
		return DrawActionField(a_spec, [&] { return Toggle("value", a_value); });
	}

	// The dropdown for a field body.
	template <class T>
	Edit EditPick(T& a_value, std::span<const Option<std::type_identity_t<T>>> a_options)
	{
		std::vector<ChoiceOption<T>> choices;
		choices.reserve(a_options.size());
		for (const auto& option : a_options)
			choices.push_back({ option.value, option.label, option.tooltip, option.enabled });
		return Choice("value", a_value, choices);
	}

	// A dropdown field row; a_options may disable entries.
	template <class T>
	Edit EditChoice(const FieldSpec& a_spec, T& a_value, const T& a_default, std::span<const Option<std::type_identity_t<T>>> a_options)
	{
		return DrawField(
			a_spec, a_value != a_default, [&] { return EditPick(a_value, a_options); }, [&] { a_value = a_default; });
	}

	// A dropdown field row without a Reset.
	template <class T>
	Edit PickChoice(const FieldSpec& a_spec, T& a_value, std::span<const Option<std::type_identity_t<T>>> a_options)
	{
		return DrawActionField(a_spec, [&] { return EditPick(a_value, a_options); });
	}

	// Wrapped text beside a label.
	inline void DrawTextField(const FieldSpec& a_spec, std::string_view a_text, Tone a_tone = Tone::kInherit)
	{
		DrawActionField(a_spec, [&] { Text(a_text, { .tone = a_tone, .wrap = true }); });
	}

	// A button as a field row; true when it is pressed.
	inline bool DrawButtonField(const FieldSpec& a_spec, const char* a_text, bool a_enabled = true)
	{
		bool pressed = false;
		DrawActionField(a_spec, [&] { pressed = Button({ .label = a_text, .enabled = a_enabled }); });
		return pressed;
	}

	template <class Field>
	FieldSpec SpecFor(const Field& a_field, const FieldPresentation& a_options)
	{
		const auto help = !a_field.help.empty() || a_options.label.empty() ? a_field.help : a_field.description;
		FieldPresentation look = a_options;
		if (look.label.empty())
			look.label = a_field.description;
		if (look.help.empty())
			look.help = help;
		FieldSpec spec{ .id = a_field.key, .look = look, .restart = a_field.description };
		if constexpr (requires { a_field.numericVector; })
			spec.numericVector = a_field.numericVector;
		return spec;
	}

	// A schema value as a field row with a Reset to a_defaults.
	template <class Field, class Settings>
		requires requires(const Field& a_field) { a_field.member; a_field.help; }
	Edit EditSetting(const Field& a_field, Settings& a_settings, const Settings& a_defaults, const FieldPresentation& a_options)
	{
		using Value = typename Field::ValueType;
		settings::Range<Value> range{};
		if constexpr (requires { a_field.edit; })
			range = a_field.edit;
		return EditSetting(SpecFor(a_field, a_options), a_settings.*a_field.member, a_defaults.*a_field.member, range);
	}

	// A schema value as a dropdown field row with a Reset to a_defaults.
	template <class Field, class Settings>
		requires requires(const Field& a_field) { a_field.member; a_field.help; }
	Edit EditChoice(const Field& a_field, Settings& a_settings, const Settings& a_defaults,
		std::span<const Option<typename Field::ValueType>> a_options, const FieldPresentation& a_dropdown)
	{
		return EditChoice(SpecFor(a_field, a_dropdown), a_settings.*a_field.member, a_defaults.*a_field.member, a_options);
	}

	// A choice field's own choices as a dropdown row.
	template <class Field, class Settings>
		requires requires(const Field& a_field) { a_field.member; a_field.help; a_field.choices; }
	Edit EditChoice(const Field& a_field, Settings& a_settings, const Settings& a_defaults, const FieldPresentation& a_dropdown)
	{
		using Value = typename Field::ValueType;
		std::vector<Option<Value>> options;
		for (const auto& choice : a_field.choices)
			options.push_back({ choice.value, std::string(choice.text) });
		return EditChoice(a_field, a_settings, a_defaults, std::span<const Option<Value>>{ options }, a_dropdown);
	}
}
