#pragma once

#include "Settings/RowFields.h"
#include "World/FormKey.h"

#include "RE/T/TESForm.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace cs::forms
{
	enum class Look : std::uint8_t
	{
		kNumber,
		kToggle,
		kColor,
		kLink
	};

	// What the engine needs before it shows a written value.
	enum class Refresh : std::uint8_t
	{
		kNone,
		// Precipitation and visual effect, rebuilt by the sky.
		kParts
	};

	// The values of a row by time, in RE::TESWeather::ColorTime's order.
	inline constexpr std::array<std::string_view, settings::kTimes> kTimeNames{
		"Sunrise", "Day", "Sunset", "Night", "Early Sunrise", "Late Sunrise", "Early Sunset", "Late Sunset"
	};

	// One saved row of a record: its description plus how the form holds it.
	struct FormField
	{
		settings::FieldView view;
		std::string group;
		Look look = Look::kNumber;
		bool byTime = false;
		// While on, the game ignores the rest of the group.
		bool coversGroup = false;
		Refresh refresh = Refresh::kNone;
		// The record type that a link takes.
		RE::ENUM_FORM_ID linkType{};
		std::function<settings::Value(const RE::TESForm&)> get;
		// False when a link's target is missing; the form is then unchanged.
		std::function<bool(RE::TESForm&, const settings::Value&)> set;
	};

	struct FormType
	{
		// The TOML section that holds its edits.
		std::string section;
		std::string name;
		RE::ENUM_FORM_ID formType{};
		// Neighbors with the same group belong together.
		std::vector<FormField> fields;
		// False while a form has no values to edit; empty if it always has.
		std::function<bool(const RE::TESForm&)> hasValues{};
	};

	inline void AddGroup(std::vector<FormField>& a_fields, std::string_view a_name, std::vector<FormField> a_rows)
	{
		for (auto& row : a_rows)
			row.group = a_name;
		std::ranges::move(a_rows, std::back_inserter(a_fields));
	}

	// Builds the rows of one record type. An access returns a reference to the
	// value in a Form&; one that also takes a time makes a row by time.
	template <class Form>
	struct Rows
	{
		using Text = settings::RowText;

		template <class Access>
		static constexpr bool kByTime = std::invocable<const Access&, Form&, std::size_t>;

		template <class Access>
		static FormField Number(const Text& a_text, Access a_access, const settings::Range<float>& a_edit, const settings::Range<float>& a_accepted = {})
		{
			FormField field{ .view = settings::NumberRow(a_text, kByTime<Access>, a_edit, a_accepted) };
			Bind<float>(
				field, a_access, [](float a_held) { return a_held; }, [](float a_value) { return std::optional{ a_value }; },
				[](float& a_held, float a_value) { a_held = a_value; });
			return field;
		}

		// The engine reads the value as a Read.
		template <std::integral Read, class Access>
		static FormField Integer(const Text& a_text, Access a_access, const settings::Range<std::int64_t>& a_edit, const settings::Range<std::int64_t>& a_accepted)
		{
			static_assert(!kByTime<Access>);
			using Held = std::remove_cvref_t<decltype(At(a_access, std::declval<Form&>(), 0))>;
			FormField field{ .view = settings::IntegerRow(a_text, a_edit, a_accepted) };
			Bind<std::int64_t>(
				field, a_access, [](Held a_held) -> std::int64_t { return static_cast<Read>(a_held); },
				[](std::int64_t a_value) { return std::optional{ static_cast<Held>(a_value) }; },
				[](Held& a_held, Held a_value) { a_held = a_value; });
			return field;
		}

		template <class Access>
		static FormField Toggle(const Text& a_text, Access a_access, std::uint32_t a_bit)
		{
			static_assert(!kByTime<Access>);
			FormField field{ .view = settings::ToggleRow(a_text), .look = Look::kToggle };
			Bind<bool>(
				field, a_access, [=](std::uint32_t a_held) { return (a_held & a_bit) != 0; },
				[](bool a_value) { return std::optional{ a_value }; },
				[=](std::uint32_t& a_held, bool a_value) { a_held = a_value ? a_held | a_bit : a_held & ~a_bit; });
			return field;
		}

		// Packed bytes; the top one stays as it is.
		template <class Access>
		static FormField Color(const Text& a_text, Access a_access)
		{
			FormField field{ .view = settings::ColorRow(a_text, kByTime<Access>), .look = Look::kColor };
			Bind<std::string>(
				field, a_access, &settings::FormatColor, [](const std::string& a_value) { return settings::ParseColor(a_value); },
				[](std::uint32_t& a_held, std::uint32_t a_value) { a_held = (a_held & 0xFF000000) | a_value; });
			return field;
		}

		template <class Access>
		static FormField Link(const Text& a_text, Access a_access)
		{
			static_assert(!kByTime<Access>);
			using Target = std::remove_pointer_t<std::remove_cvref_t<decltype(At(a_access, std::declval<Form&>(), 0))>>;
			FormField field{ .view = settings::LinkRow(a_text), .look = Look::kLink, .linkType = Target::FORM_ID };
			Bind<std::string>(
				field, a_access, [](const Target* a_held) { return engine::FormKey(a_held); },
				[](const std::string& a_value) -> std::optional<Target*> {
					if (a_value.empty())
						return nullptr;
					auto* form = engine::LookupFormKey(a_value);
					return form && form->Is(Target::FORM_ID) ? std::optional{ static_cast<Target*>(form) } : std::nullopt;
				},
				[](Target*& a_held, Target* a_value) { a_held = a_value; });
			return field;
		}

	private:
		template <class Access>
		static decltype(auto) At(const Access& a_access, Form& a_form, [[maybe_unused]] std::size_t a_time)
		{
			if constexpr (kByTime<Access>)
				return std::invoke(a_access, a_form, a_time);
			else
				return std::invoke(a_access, a_form);
		}

		// a_encode reads one place, a_decode checks a saved value for it.
		template <class T, class Access, class Encode, class Decode, class Store>
		static void Bind(FormField& a_field, Access a_access, Encode a_encode, Decode a_decode, Store a_store)
		{
			using Values = std::conditional_t<std::same_as<T, float>, settings::Float8, settings::StringList>;
			a_field.byTime = kByTime<Access>;
			a_field.get = [=](const RE::TESForm& a_form) -> settings::Value {
				auto& form = const_cast<Form&>(static_cast<const Form&>(a_form));
				if constexpr (kByTime<Access>) {
					Values row;
					if constexpr (std::same_as<Values, settings::StringList>)
						row.resize(settings::kTimes);
					for (std::size_t i = 0; i < settings::kTimes; ++i)
						row[i] = a_encode(At(a_access, form, i));
					return row;
				} else {
					return T{ a_encode(At(a_access, form, 0)) };
				}
			};
			a_field.set = [=](RE::TESForm& a_form, const settings::Value& a_value) {
				auto& form = static_cast<Form&>(a_form);
				if constexpr (kByTime<Access>) {
					const auto& row = std::get<Values>(a_value);
					// The row's reader checked every value.
					for (std::size_t i = 0; i < settings::kTimes; ++i)
						a_store(At(a_access, form, i), *a_decode(row[i]));
				} else {
					const auto value = a_decode(std::get<T>(a_value));
					if (!value)
						return false;
					a_store(At(a_access, form, 0), *value);
				}
				return true;
			};
		}
	};

	const FormType& Weathers();
	const FormType& Cells();
	const FormType& LightingTemplates();
	const FormType& VisualEffects();
	const FormType& Precipitation();
}
