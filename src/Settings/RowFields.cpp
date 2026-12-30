#include "Settings/RowFields.h"

#include "Utils/HexColor.h"
#include "World/FormKey.h"

#include <algorithm>
#include <utility>

namespace cs::settings
{
	namespace
	{
		std::expected<std::string, std::string> ReadColor(const std::string& a_key, const toml::node& a_node)
		{
			const auto color = ParseColor(a_node.value_or(std::string_view{}));
			return color ? std::expected<std::string, std::string>{ FormatColor(*color) } : std::unexpected(a_key + ": expected \"#RRGGBB\"");
		}

		FieldView Describe(const RowText& a_text, Value a_default)
		{
			return { .key = a_text.key, .description = a_text.label, .help = a_text.help, .defaultValue = std::move(a_default) };
		}
	}

	std::string FormatColor(std::uint32_t a_packed)
	{
		return util::FormatHexColor({ static_cast<std::uint8_t>(a_packed), static_cast<std::uint8_t>(a_packed >> 8), static_cast<std::uint8_t>(a_packed >> 16) });
	}

	std::optional<std::uint32_t> ParseColor(std::string_view a_text)
	{
		return util::ParseHexColor(a_text).transform([](const util::Rgb& a_color) { return a_color[0] | a_color[1] << 8 | static_cast<std::uint32_t>(a_color[2]) << 16; });
	}

	FieldView NumberRow(const RowText& a_text, const Range<float>& a_edit, const Range<float>& a_accepted)
	{
		auto view = Describe(a_text, std::clamp(0.0f, a_accepted.min, a_accepted.max));
		view.minimum = a_accepted.min;
		view.maximum = a_accepted.max;
		view.editMinimum = a_edit.min;
		view.editMaximum = a_edit.max;
		view.read = [key = a_text.key, a_accepted](const toml::node& a_node) -> std::expected<Value, std::string> {
			float value = 0.0f;
			if (feature_config::ReadFloat(a_node, value) != feature_config::ScalarReadStatus::kValid)
				return std::unexpected(key + ": expected number");
			return std::clamp(value, a_accepted.min, a_accepted.max);
		};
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
		auto view = Describe(a_text, a_byTime ? Value{ StringList(kTimes, FormatColor(0)) } : Value{ FormatColor(0) });
		view.read = [key = a_text.key, a_byTime](const toml::node& a_node) -> std::expected<Value, std::string> {
			if (!a_byTime)
				return ReadColor(key, a_node);
			const auto* values = a_node.as_array();
			if (!values || values->size() != kTimes)
				return std::unexpected(key + ": expected " + std::to_string(kTimes) + " values");
			StringList row;
			for (const auto& one : *values) {
				auto color = ReadColor(key, one);
				if (!color)
					return std::unexpected(std::move(color.error()));
				row.push_back(std::move(*color));
			}
			return row;
		};
		return view;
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

	FieldView NamesRow(const RowText& a_text)
	{
		auto view = Describe(a_text, StringList{});
		view.read = [key = a_text.key](const toml::node& a_node) -> std::expected<Value, std::string> {
			if (auto names = ReadStringList(a_node))
				return std::move(*names);
			return std::unexpected(key + ": expected array of strings");
		};
		return view;
	}
}
