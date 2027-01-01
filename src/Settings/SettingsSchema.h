#pragma once

#include "Settings/FeatureConfig.h"
#include "Settings/SettingsMetadata.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace cs::settings
{
	template <class T>
	struct Range
	{
		T min = std::numeric_limits<T>::lowest();
		T max = std::numeric_limits<T>::max();
	};

	template <>
	struct Range<std::string>
	{};

	template <>
	struct Range<StringList>
	{};

	template <class T>
		requires std::is_enum_v<T>
	struct Range<T>
	{
		T min = static_cast<T>(std::numeric_limits<std::underlying_type_t<T>>::lowest());
		T max = static_cast<T>(std::numeric_limits<std::underlying_type_t<T>>::max());
	};

	inline bool AcceptSetting(
		feature_config::ScalarReadStatus a_status,
		std::string_view a_key,
		std::string_view a_expected,
		std::string& a_error)
	{
		using enum feature_config::ScalarReadStatus;
		if (a_status == kMissing || a_status == kValid)
			return true;

		a_error = std::string(a_key) + ": ";
		switch (a_status) {
		case kWrongType:
			a_error += "expected " + std::string(a_expected);
			break;
		case kInvalidValue:
			a_error += "invalid value";
			break;
		case kOutOfRange:
			a_error += "value is out of range";
			break;
		default:
			break;
		}
		return false;
	}

	// The shared `.Help("...")` builder: a long-form description beside the control.
	template <class Derived>
	struct WithHelp
	{
		std::string_view help;

		constexpr Derived Help(std::string_view a_help) const
		{
			auto result = static_cast<const Derived&>(*this);
			result.help = a_help;
			return result;
		}
	};

	template <class Settings, class T>
	struct Field : WithHelp<Field<Settings, T>>
	{
		static_assert(
			std::integral<T> || std::is_enum_v<T> ||
			std::same_as<T, float> || std::same_as<T, double> ||
			std::same_as<T, std::string>);

		using SettingsType = Settings;
		using ValueType = T;
		using ScalarType = typename std::conditional_t<
			std::is_enum_v<T>, std::underlying_type<T>, std::type_identity<T>>::type;

		std::string_view key;
		std::string_view description;
		T Settings::* member;
		Range<T> accepted;
		Range<T> edit;
		ApplyTiming timing;

		constexpr Field(std::string_view a_key, std::string_view a_description, T Settings::* a_member,
			Range<T> a_range = {}, ApplyTiming a_timing = ApplyTiming::kImmediate) :
			Field(a_key, a_description, a_member, a_range, a_range, a_timing)
		{}

		constexpr Field(
			std::string_view a_key,
			std::string_view a_description,
			T Settings::* a_member,
			Range<T> a_accepted,
			Range<T> a_edit,
			ApplyTiming a_timing = ApplyTiming::kImmediate) :
			key(a_key), description(a_description), member(a_member), accepted(a_accepted), edit(a_edit), timing(a_timing)
		{}

		bool Read(const toml::table& a_table, Settings& a_value, std::string& a_error) const
		{
			using namespace feature_config;
			auto& value = a_value.*member;
			ScalarReadStatus status;
			std::string_view expected;
			if constexpr (std::same_as<T, bool>) {
				status = ReadBool(a_table, key, value);
				expected = "boolean";
			} else if constexpr (std::integral<T> || std::is_enum_v<T>) {
				// Clamp so a config saved under a wider range keeps its feature loading.
				std::int64_t integer = 0;
				status = ReadSignedInteger(a_table, key, integer,
					std::numeric_limits<std::int64_t>::lowest(), std::numeric_limits<std::int64_t>::max());
				if (status == ScalarReadStatus::kValid) {
					const auto lo = static_cast<ScalarType>(accepted.min);
					const auto hi = static_cast<ScalarType>(accepted.max);
					if constexpr (std::is_signed_v<ScalarType>)
						value = static_cast<T>(std::clamp<std::int64_t>(integer, lo, hi));
					else
						value = static_cast<T>(integer < 0 ? lo : std::clamp<std::uint64_t>(static_cast<std::uint64_t>(integer), lo, hi));
				}
				expected = "integer";
			} else if constexpr (std::same_as<T, float> || std::same_as<T, double>) {
				T number{};
				if constexpr (std::same_as<T, float>)
					status = ReadFloat(a_table, key, number, std::numeric_limits<T>::lowest(), std::numeric_limits<T>::max());
				else
					status = ReadDouble(a_table, key, number, std::numeric_limits<T>::lowest(), std::numeric_limits<T>::max());
				if (status == ScalarReadStatus::kValid)
					value = std::clamp(number, accepted.min, accepted.max);
				expected = "number";
			} else {
				status = ReadString(a_table, key, value);
				expected = "string";
			}
			return AcceptSetting(status, key, expected, a_error);
		}

		void Write(toml::table& a_table, const Settings& a_value) const
		{
			const auto& value = a_value.*member;
			if constexpr (std::floating_point<T>)
				a_table.insert_or_assign(key, static_cast<double>(value));
			else if constexpr ((std::integral<T> && !std::same_as<T, bool>) || std::is_enum_v<T>) {
				if constexpr (std::is_unsigned_v<ScalarType>) {
					if (static_cast<std::uint64_t>(value) > static_cast<std::uint64_t>(INT64_MAX))
						throw std::out_of_range("settings." + std::string(key) + ": value is out of range");
				}
				a_table.insert_or_assign(key, static_cast<std::int64_t>(value));
			} else
				a_table.insert_or_assign(key, value);
		}
	};

	template <class T>
	struct Choice
	{
		std::string_view text;
		T value;
	};

	template <class Settings, std::size_t N>
	struct FloatArrayField : WithHelp<FloatArrayField<Settings, N>>
	{
		using SettingsType = Settings;
		using ValueType = std::array<float, N>;

		std::string_view key;
		std::string_view description;
		ValueType Settings::* member;
		ApplyTiming timing;

		// Three numbers normally open the colour picker. A grade may need
		// negative offsets or values above one.
		bool numericVector = false;

		constexpr FloatArrayField AsVector() const
			requires(N == 3)
		{
			auto result = *this;
			result.numericVector = true;
			return result;
		}

		constexpr FloatArrayField(std::string_view a_key, std::string_view a_description, ValueType Settings::* a_member,
			ApplyTiming a_timing = ApplyTiming::kImmediate) :
			key(a_key), description(a_description), member(a_member), timing(a_timing)
		{}

		bool Read(const toml::table& a_table, Settings& a_value, std::string& a_error) const
		{
			const auto* node = a_table.get(key);
			if (!node)
				return true;
			const auto* values = node->as_array();
			if (!values || values->size() != N) {
				a_error = std::string(key) + ": expected " + std::to_string(N) + " numbers";
				return false;
			}
			auto candidate = a_value.*member;
			for (std::size_t i = 0; i < candidate.size(); ++i) {
				if (!AcceptSetting(feature_config::ReadFloat((*values)[i], candidate[i]), key, "number", a_error))
					return false;
			}
			a_value.*member = candidate;
			return true;
		}

		void Write(toml::table& a_table, const Settings& a_value) const
		{
			toml::array values;
			for (float value : a_value.*member)
				values.push_back(static_cast<double>(value));
			a_table.insert_or_assign(key, std::move(values));
		}
	};

	template <class Settings>
	struct StringListField : WithHelp<StringListField<Settings>>
	{
		using SettingsType = Settings;
		using ValueType = StringList;

		std::string_view key;
		std::string_view description;
		ValueType Settings::* member;
		ApplyTiming timing;

		constexpr StringListField(std::string_view a_key, std::string_view a_description, ValueType Settings::* a_member,
			ApplyTiming a_timing = ApplyTiming::kImmediate) :
			key(a_key), description(a_description), member(a_member), timing(a_timing)
		{}

		bool Read(const toml::table& a_table, Settings& a_value, std::string& a_error) const
		{
			const auto* node = a_table.get(key);
			if (!node)
				return true;
			const auto* values = node->as_array();
			if (!values) {
				a_error = std::string(key) + ": expected array of strings";
				return false;
			}
			StringList candidate;
			candidate.reserve(values->size());
			for (const auto& element : *values) {
				const auto* text = element.as_string();
				if (!text) {
					a_error = std::string(key) + ": expected array of strings";
					return false;
				}
				candidate.push_back(text->get());
			}
			a_value.*member = std::move(candidate);
			return true;
		}

		void Write(toml::table& a_table, const Settings& a_value) const
		{
			toml::array values;
			for (const auto& text : a_value.*member)
				values.push_back(text);
			a_table.insert_or_assign(key, std::move(values));
		}
	};

	template <class Settings>
	using Float2Field = FloatArrayField<Settings, 2>;
	template <class Settings>
	using Float3Field = FloatArrayField<Settings, 3>;
	template <class Settings>
	using ColorField = FloatArrayField<Settings, 4>;

	template <class Settings, class T>
	struct ChoiceField : WithHelp<ChoiceField<Settings, T>>
	{
		using SettingsType = Settings;
		using ValueType = T;

		std::string_view key;
		std::string_view description;
		T Settings::* member;
		std::span<const Choice<T>> choices;
		ApplyTiming timing;

		template <std::size_t N>
		constexpr ChoiceField(
			std::string_view a_key,
			std::string_view a_description,
			T Settings::* a_member,
			const std::array<Choice<T>, N>& a_choices,
			ApplyTiming a_timing = ApplyTiming::kImmediate) :
			key(a_key), description(a_description), member(a_member), choices(a_choices), timing(a_timing)
		{}

		bool Read(const toml::table& a_table, Settings& a_value, std::string& a_error) const
		{
			std::string text;
			const auto status = feature_config::ReadString(a_table, key, text);
			if (status != feature_config::ScalarReadStatus::kValid)
				return AcceptSetting(status, key, "string", a_error);
			for (const auto& choice : choices) {
				if (choice.text == text) {
					a_value.*member = choice.value;
					return true;
				}
			}
			a_error = std::string(key) + ": not a valid choice";
			return false;
		}

		void Write(toml::table& a_table, const Settings& a_value) const
		{
			for (const auto& choice : choices) {
				if (choice.value == a_value.*member) {
					a_table.insert_or_assign(key, choice.text);
					return;
				}
			}
			throw std::invalid_argument("settings." + std::string(key) + ": invalid value");
		}
	};

	template <class T, class... Fields>
	struct FieldFor;
	template <class T, class Field, class... Rest>
	struct FieldFor<T, Field, Rest...> :
		std::conditional_t<std::same_as<T, typename Field::ValueType>, std::type_identity<Field>, FieldFor<T, Rest...>>
	{};

	// MSVC instantiates tuple_element recursively for every index in std::apply.
	// Keep large field lists in a single pack so visiting them stays linear.
	template <class... Fields>
	struct FieldList
	{
		static constexpr auto Pack(Fields... a_fields)
		{
			return [=](auto&& a_visit) -> decltype(auto) { return a_visit(a_fields...); };
		}

		decltype(Pack(std::declval<Fields>()...)) visit;
		constexpr FieldList(Fields... a_fields) : visit(Pack(a_fields...)) {}
	};

	template <class List>
	struct Schema;

	template <class List>
	Schema(List) -> Schema<List>;

	template <template <class...> class List, class First, class... Rest>
	struct Schema<List<First, Rest...>>
	{
		using SettingsType = typename First::SettingsType;
		static_assert((std::same_as<SettingsType, typename Rest::SettingsType> && ...));
		List<First, Rest...> fields;

		template <class Fn>
		constexpr decltype(auto) Apply(Fn&& a_visit) const
		{
			if constexpr (requires { fields.visit; })
				return fields.visit(a_visit);
			else
				return std::apply(a_visit, fields);
		}

		// The field bound to a settings member.
		template <class T>
		constexpr const typename FieldFor<T, First, Rest...>::type& Find(T SettingsType::* a_member) const
		{
			using Found = typename FieldFor<T, First, Rest...>::type;
			const Found* found = nullptr;
			Apply([&](const auto&... a_fields) {
				const auto match = [&](const auto& a_field) {
					if constexpr (std::same_as<Found, std::remove_cvref_t<decltype(a_field)>>) {
						if (a_field.member == a_member)
							found = &a_field;
					}
				};
				(match(a_fields), ...);
			});
			if (!found)
				throw std::invalid_argument("Settings member is not in the schema");
			return *found;
		}

		template <class T>
		constexpr Range<T> EditRange(T SettingsType::* a_member) const
		{
			return Find(a_member).edit;
		}
	};

	template <class T>
	Value EncodeValue(const T& a_value)
	{
		if constexpr (std::is_enum_v<T>)
			return EncodeValue(static_cast<std::underlying_type_t<T>>(a_value));
		else if constexpr (std::same_as<T, bool> || std::floating_point<T> || std::same_as<T, std::string> || FloatArray<T> || std::same_as<T, StringList>)
			return a_value;
		else if constexpr (std::is_signed_v<T>)
			return static_cast<std::int64_t>(a_value);
		else
			return static_cast<std::uint64_t>(a_value);
	}

	template <class Field>
	Value FieldValue(const Field& a_field, const typename Field::SettingsType& a_value)
	{
		if constexpr (requires { a_field.choices; }) {
			for (const auto& choice : a_field.choices) {
				if (choice.value == a_value.*a_field.member)
					return std::string(choice.text);
			}
			throw std::invalid_argument("Invalid default choice");
		} else {
			return EncodeValue(a_value.*a_field.member);
		}
	}

	template <class List>
	SchemaView MakeSchemaView(
		const Schema<List>& a_schema,
		const typename Schema<List>::SettingsType& a_defaults = {})
	{
		SchemaView result;
		a_schema.Apply([&](const auto&... a_fields) {
			const auto append = [&](const auto& field) {
				using F = std::remove_cvref_t<decltype(field)>;
				FieldView view{
					.key = std::string(field.key),
					.description = std::string(field.description),
					.help = std::string(field.help),
					.defaultValue = FieldValue(field, a_defaults),
					.timing = field.timing,
					.read = [field](const toml::node& node) -> std::expected<Value, std::string> {
						toml::table table;
						table.insert(field.key, node);
						typename F::SettingsType value{};
						std::string error;
						if (!field.Read(table, value, error))
							return std::unexpected(std::move(error));
						return FieldValue(field, value);
					}
				};
				if constexpr (requires { field.numericVector; })
					view.numericVector = field.numericVector;
				if constexpr (requires { field.accepted.min; }) {
					view.minimum = EncodeValue(field.accepted.min);
					view.maximum = EncodeValue(field.accepted.max);
					view.editMinimum = EncodeValue(field.edit.min);
					view.editMaximum = EncodeValue(field.edit.max);
				}
				result.push_back(std::move(view));
			};
			(append(a_fields), ...);
		});
		return result;
	}

	template <class List>
	bool ParseTable(
		const Schema<List>& a_schema,
		const toml::table& a_table,
		typename Schema<List>::SettingsType& a_candidate,
		std::string& a_error)
	{
		a_error.clear();
		auto candidate = a_candidate;
		const bool valid = a_schema.Apply([&](const auto&... a_fields) {
			return (a_fields.Read(a_table, candidate, a_error) && ...);
		});
		if (valid)
			a_candidate = std::move(candidate);
		return valid;
	}

	template <class List>
	bool Parse(
		const Schema<List>& a_schema,
		const toml::table& a_featureTable,
		typename Schema<List>::SettingsType& a_candidate,
		std::string& a_error)
	{
		a_error.clear();
		const auto* node = a_featureTable.get("settings");
		if (!node)
			return true;
		const auto* table = node->as_table();
		if (!table) {
			a_error = "settings: expected table";
			return false;
		}
		if (ParseTable(a_schema, *table, a_candidate, a_error))
			return true;
		a_error.insert(0, "settings.");
		return false;
	}

	template <class List>
	toml::table SerializeFull(
		const Schema<List>& a_schema,
		const typename Schema<List>::SettingsType& a_value)
	{
		toml::table table;
		a_schema.Apply([&](const auto&... a_fields) {
			(a_fields.Write(table, a_value), ...);
		});
		return table;
	}

	template <class List>
	toml::table SerializeDelta(
		const Schema<List>& a_schema,
		const typename Schema<List>::SettingsType& a_value,
		const typename Schema<List>::SettingsType& a_defaults)
	{
		toml::table table;
		a_schema.Apply([&](const auto&... a_fields) {
			const auto write = [&](const auto& a_field) {
				if (a_value.*a_field.member != a_defaults.*a_field.member)
					a_field.Write(table, a_value);
			};
			(write(a_fields), ...);
		});
		return table;
	}
}
