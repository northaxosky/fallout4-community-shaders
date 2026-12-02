#pragma once

#include <concepts>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <toml++/toml.hpp>

namespace cs::telemetry
{
	// TOML integers are signed 64-bit, so larger counters saturate.
	template <std::unsigned_integral T>
	[[nodiscard]] constexpr std::int64_t SaturateToInt64(T a_value) noexcept
	{
		constexpr auto max = static_cast<std::make_unsigned_t<std::int64_t>>(
			std::numeric_limits<std::int64_t>::max());
		return static_cast<std::int64_t>(a_value > max ? max : a_value);
	}

	class Sink
	{
	public:
		Sink& Field(std::string_view a_key, std::string_view a_value);
		// Literals would otherwise take the pointer-to-bool conversion over string_view.
		Sink& Field(std::string_view a_key, const char* a_value)
		{
			return Field(a_key, std::string_view(a_value ? a_value : ""));
		}
		Sink& Field(std::string_view a_key, std::int64_t a_value);
		Sink& Field(std::string_view a_key, double a_value);
		Sink& Field(std::string_view a_key, bool a_value);
		// The line renders an array as one quoted, space-separated value.
		Sink& Field(std::string_view a_key, toml::array a_value);
		template <std::integral T>
			requires(!std::same_as<std::remove_cv_t<T>, bool> &&
					 !std::same_as<std::remove_cv_t<T>, std::int64_t>)
		Sink& Field(std::string_view a_key, T a_value)
		{
			if constexpr (std::is_signed_v<T>)
				return Field(a_key, static_cast<std::int64_t>(a_value));
			else
				return Field(a_key, SaturateToInt64(a_value));
		}
		Sink& Dimensions(std::string_view a_key, std::uint32_t a_width,
			std::uint32_t a_height);

		std::string ToLine() const;
		const toml::table& AsTable() const noexcept;

	private:
		template <class T>
		Sink& Insert(std::string_view a_key, T&& a_value);

		toml::table _table;
		// The table sorts its keys; the line keeps insertion order.
		std::vector<std::string> _order;
	};

	std::uint64_t CurrentFrame() noexcept;
	void Install();

	namespace pump
	{
		void Tick();
		void RequestDump() noexcept;
		void SetEnabled(bool a_enabled);
		void SetIntervalSeconds(std::uint32_t a_interval);
		bool Enabled() noexcept;
		std::uint32_t IntervalSeconds() noexcept;
	}  // namespace pump
}  // namespace cs::telemetry
