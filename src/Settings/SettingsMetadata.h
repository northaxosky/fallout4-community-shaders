#pragma once

#include <array>
#include <concepts>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <toml++/toml.hpp>

namespace cs::settings
{
	enum class ApplyTiming
	{
		kImmediate,
		kNextLaunch
	};

	using Float2 = std::array<float, 2>;
	using Float3 = std::array<float, 3>;
	using Color4 = std::array<float, 4>;
	using Float8 = std::array<float, 8>;
	template <class T>
	concept FloatArray = requires { std::tuple_size<T>::value; } && std::same_as<T, std::array<float, std::tuple_size<T>::value>>;
	using StringList = std::vector<std::string>;
	using Value = std::variant<bool, std::int64_t, std::uint64_t, float, double, std::string, Float2, Float3, Color4, Float8, StringList>;

	struct FieldView
	{
		std::string key;
		std::string description;
		// Long-form explanation for editors; empty for none.
		std::string help;
		Value defaultValue;
		std::optional<Value> minimum;
		std::optional<Value> maximum;
		// Slider bounds; may be narrower than the accepted range.
		std::optional<Value> editMinimum;
		std::optional<Value> editMaximum;
		ApplyTiming timing = ApplyTiming::kImmediate;
		// Read from older files; written only while it holds a value.
		bool retired = false;
		bool numericVector = false;
		std::function<std::expected<Value, std::string>(const toml::node&)> read;
	};

	using SchemaView = std::vector<FieldView>;
	using Values = std::map<std::string, Value, std::less<>>;

	struct Section
	{
		std::vector<std::string> path;
		SchemaView fields;
		bool openMap = false;
		// Shared by fields without their own description.
		std::string description;
		// Open map whose values are tables of these fields; empty for none.
		SchemaView entry;
		// The canonical spelling of an entry's name; empty for a foreign name.
		std::function<std::string(std::string_view)> entryName;
		// Layers merge an entry's fields; otherwise the highest entry wins whole.
		bool mergeRows = false;
	};

	using Registry = std::vector<Section>;

	std::string FormatValue(const Value& a_value);
	void WriteValue(toml::table& a_table, std::string_view a_key, const Value& a_value);
	// Every field at its default; the base a partial document overlays.
	toml::table DefaultValues(const SchemaView& a_schema);
}
