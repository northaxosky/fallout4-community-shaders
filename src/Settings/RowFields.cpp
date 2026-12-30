#include "Settings/RowFields.h"

#include "World/FormKey.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace cs::settings
{
	namespace
	{
		std::expected<std::string, std::string> ReadColor(const toml::node& a_node)
		{
			const auto color = ParseColor(a_node.value_or(std::string_view{}));
			return color ? std::expected<std::string, std::string>{ FormatColor(*color) } : std::unexpected("expected \"#RRGGBB\"");
		}

		std::expected<float, std::string> ReadNumber(const toml::node& a_node)
		{
			float value = 0.0f;
			if (feature_config::ReadFloat(a_node, value) == feature_config::ScalarReadStatus::kValid)
				return value;
			return std::unexpected("expected number");
		}

		FieldView Describe(const RowText& a_text, Value a_default)
		{
			return { .key = a_text.key, .description = a_text.label, .help = a_text.help, .defaultValue = std::move(a_default) };
		}

		// T is one value and Row holds kTimes of them.
		template <class T, class Row, class ReadOne>
		FieldView MakeRow(const RowText& a_text, bool a_byTime, const T& a_default, ReadOne a_read)
		{
			Row defaults;
			if constexpr (std::same_as<Row, StringList>)
				defaults.resize(kTimes);
			std::ranges::fill(defaults, a_default);
			auto view = Describe(a_text, a_byTime ? Value{ defaults } : Value{ a_default });
			view.read = [key = a_text.key, a_byTime, row = std::move(defaults), a_read](const toml::node& a_node) -> std::expected<Value, std::string> {
				const auto read = [&](const toml::node& a_one) {
					return a_read(a_one).transform_error([&](const std::string& a_error) { return key + ": " + a_error; });
				};
				if (!a_byTime)
					return read(a_node).transform([](auto&& a_value) { return Value{ std::move(a_value) }; });
				const auto* values = a_node.as_array();
				if (!values || values->size() != kTimes)
					return std::unexpected(key + ": expected " + std::to_string(kTimes) + " values");
				auto result = row;
				for (std::size_t i = 0; i < kTimes; ++i) {
					auto value = read((*values)[i]);
					if (!value)
						return std::unexpected(std::move(value.error()));
					result[i] = std::move(*value);
				}
				return Value{ std::move(result) };
			};
			return view;
		}
	}

	std::string FormatColor(std::uint32_t a_packed)
	{
		return std::format("#{:02X}{:02X}{:02X}", a_packed & 0xFF, (a_packed >> 8) & 0xFF, (a_packed >> 16) & 0xFF);
	}

	std::optional<std::uint32_t> ParseColor(std::string_view a_text)
	{
		std::uint32_t rgb = 0;
		if (a_text.size() != 7 || a_text.front() != '#')
			return std::nullopt;
		const auto [end, error] = std::from_chars(a_text.data() + 1, a_text.data() + a_text.size(), rgb, 16);
		if (error != std::errc{} || end != a_text.data() + a_text.size())
			return std::nullopt;
		return (rgb >> 16) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16);
	}

	FieldView NumberRow(const RowText& a_text, bool a_byTime, const Range<float>& a_edit, const Range<float>& a_accepted)
	{
		auto view = MakeRow<float, Float8>(a_text, a_byTime, std::clamp(0.0f, a_accepted.min, a_accepted.max), [a_accepted](const toml::node& a_node) {
			return ReadNumber(a_node).transform([&](float a_value) { return std::clamp(a_value, a_accepted.min, a_accepted.max); });
		});
		view.minimum = a_accepted.min;
		view.maximum = a_accepted.max;
		view.editMinimum = a_edit.min;
		view.editMaximum = a_edit.max;
		return view;
	}

	FieldView IntegerRow(const RowText& a_text, const Range<std::int64_t>& a_edit, const Range<std::int64_t>& a_accepted)
	{
		auto view = Describe(a_text, std::clamp<std::int64_t>(0, a_accepted.min, a_accepted.max));
		view.minimum = a_accepted.min;
		view.maximum = a_accepted.max;
		view.editMinimum = a_edit.min;
		view.editMaximum = a_edit.max;
		view.read = [key = a_text.key, a_accepted](const toml::node& a_node) -> std::expected<Value, std::string> {
			const auto* value = a_node.as_integer();
			if (!value)
				return std::unexpected(key + ": expected integer");
			return std::clamp(value->get(), a_accepted.min, a_accepted.max);
		};
		return view;
	}

	FieldView ToggleRow(const RowText& a_text)
	{
		auto view = Describe(a_text, false);
		view.read = [key = a_text.key](const toml::node& a_node) -> std::expected<Value, std::string> {
			const auto* value = a_node.as_boolean();
			if (!value)
				return std::unexpected(key + ": expected boolean");
			return value->get();
		};
		return view;
	}

	FieldView ColorRow(const RowText& a_text, bool a_byTime)
	{
		return MakeRow<std::string, StringList>(a_text, a_byTime, FormatColor(0), &ReadColor);
	}

	FieldView LinkRow(const RowText& a_text)
	{
		auto view = Describe(a_text, std::string{});
		view.read = [key = a_text.key](const toml::node& a_node) -> std::expected<Value, std::string> {
			if (const auto text = a_node.value<std::string_view>()) {
				auto link = engine::NormalizeFormKey(*text);
				if (text->empty() || !link.empty())
					return link;
			}
			return std::unexpected(key + ": expected \"0xLocalFormID~Plugin.ext\" or an empty string");
		};
		return view;
	}
}
