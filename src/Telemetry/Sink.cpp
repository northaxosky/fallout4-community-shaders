#include "Telemetry/Telemetry.h"

#include <charconv>
#include <system_error>
#include <utility>

namespace cs::telemetry
{
	namespace
	{
		void AppendInteger(std::string& a_line, std::int64_t a_value)
		{
			char buffer[32]{};
			const auto result = std::to_chars(std::begin(buffer), std::end(buffer), a_value);
			if (result.ec == std::errc{})
				a_line.append(buffer, result.ptr);
		}

		void AppendDouble(std::string& a_line, double a_value)
		{
			char buffer[64]{};
			const auto result = std::to_chars(
				std::begin(buffer), std::end(buffer), a_value, std::chars_format::general);
			if (result.ec == std::errc{})
				a_line.append(buffer, result.ptr);
		}

		void AppendString(std::string& a_line, std::string_view a_value)
		{
			const bool quote = a_value.find_first_of(" =\"\t\r\n") != std::string_view::npos;
			if (!quote) {
				a_line.append(a_value);
				return;
			}

			a_line.push_back('"');
			for (const char c : a_value) {
				switch (c) {
				case '\\':
					a_line.append("\\\\");
					break;
				case '"':
					a_line.append("\\\"");
					break;
				case '\t':
					a_line.append("\\t");
					break;
				case '\r':
					a_line.append("\\r");
					break;
				case '\n':
					a_line.append("\\n");
					break;
				default:
					a_line.push_back(c);
					break;
				}
			}
			a_line.push_back('"');
		}

		void AppendValue(std::string& a_line, const toml::node& a_node)
		{
			a_node.visit([&](const auto& a_value) {
				using Node = std::remove_cvref_t<decltype(a_value)>;
				if constexpr (toml::is_string<Node>) {
					AppendString(a_line, a_value.get());
				} else if constexpr (toml::is_integer<Node>) {
					AppendInteger(a_line, a_value.get());
				} else if constexpr (toml::is_floating_point<Node>) {
					AppendDouble(a_line, a_value.get());
				} else if constexpr (toml::is_boolean<Node>) {
					a_line.push_back(a_value.get() ? '1' : '0');
				} else if constexpr (toml::is_array<Node>) {
					std::string joined;
					for (const auto& element : a_value) {
						if (!joined.empty())
							joined.push_back(' ');
						AppendValue(joined, element);
					}
					AppendString(a_line, joined);
				}
			});
		}
	}

	template <class T>
	Sink& Sink::Insert(std::string_view a_key, T&& a_value)
	{
		if (_table.insert_or_assign(a_key, std::forward<T>(a_value)).second)
			_order.emplace_back(a_key);
		return *this;
	}

	Sink& Sink::Field(std::string_view a_key, std::string_view a_value)
	{
		return Insert(a_key, std::string(a_value));
	}

	Sink& Sink::Field(std::string_view a_key, std::int64_t a_value)
	{
		return Insert(a_key, a_value);
	}

	Sink& Sink::Field(std::string_view a_key, double a_value)
	{
		return Insert(a_key, a_value);
	}

	Sink& Sink::Field(std::string_view a_key, bool a_value)
	{
		return Insert(a_key, a_value);
	}

	Sink& Sink::Field(std::string_view a_key, toml::array a_value)
	{
		return Insert(a_key, std::move(a_value));
	}

	Sink& Sink::Dimensions(
		std::string_view a_key,
		std::uint32_t a_width,
		std::uint32_t a_height)
	{
		char buffer[32]{};
		auto widthResult = std::to_chars(std::begin(buffer), std::end(buffer), a_width);
		if (widthResult.ec != std::errc{})
			return Field(a_key, std::string_view{});
		*widthResult.ptr++ = 'x';
		const auto heightResult = std::to_chars(widthResult.ptr, std::end(buffer), a_height);
		if (heightResult.ec != std::errc{})
			return Field(a_key, std::string_view{});
		return Field(a_key, std::string_view(buffer, heightResult.ptr));
	}

	std::string Sink::ToLine() const
	{
		std::string line;
		for (const auto& key : _order) {
			if (!line.empty())
				line.push_back(' ');
			line.append(key);
			line.push_back('=');
			AppendValue(line, *_table.get(key));
		}
		return line;
	}

	const toml::table& Sink::AsTable() const noexcept
	{
		return _table;
	}
}
