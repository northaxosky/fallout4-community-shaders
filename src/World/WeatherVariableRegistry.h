#pragma once

#include "World/FormProfileRegistry.h"
#include "World/Weather.h"

namespace cs::weather
{
	// Per-weather overrides that blend with the weather transition.
	template <class Schema>
	class VariableRegistry final : public profiles::Registry<Schema>
	{
	public:
		using Settings = typename Schema::SettingsType;

		VariableRegistry(const Schema& a_schema, std::span<const std::string_view> a_keys) :
			profiles::Registry<Schema>("weather", a_schema, a_keys)
		{}

		// FO4: the engine clears previous weather before the transition ends.
		Settings EvaluateCurrentWeather(const Settings& a_base)
		{
			const auto weather = engine::SnapshotWeather();
			const auto current = engine::FormKey(weather.current);
			if (weather.previous)
				_enginePrevious = engine::FormKey(weather.previous);
			return Evaluate(a_base, _enginePrevious, current, weather.transitionPct);
		}

		Settings Evaluate(const Settings& a_base, std::string_view a_previous, std::string_view a_current, float a_factor)
		{
			const std::scoped_lock lock(this->_mutex);
			const auto* from = this->Find(a_previous);
			const auto* to = this->Find(a_current);
			const bool begin = !_initialized || a_current != _current || a_previous != _previous || a_factor < _factor;
			if (begin)
				_start = _initialized ? _live : a_base;
			Settings result = a_base;
			std::apply([&](const auto&... fields) {
				const auto apply = [&](const auto& field) {
					const bool hasFrom = from && from->keys.contains(field.key);
					const bool hasTo = to && to->keys.contains(field.key);
					if (!hasFrom && !hasTo)
						return;
					if (begin && hasFrom)
						_start.*field.member = from->values.*field.member;
					const auto& first = _start.*field.member;
					const auto& last = hasTo ? to->values.*field.member : a_base.*field.member;
					auto& value = result.*field.member;
					using T = typename std::remove_cvref_t<decltype(field)>::ValueType;
					if constexpr (std::same_as<T, settings::Float3> || std::same_as<T, settings::Color4>) {
						for (std::size_t i = 0; i < value.size(); ++i)
							value[i] = std::lerp(first[i], last[i], a_factor);
					} else if constexpr (std::floating_point<T>) {
						value = std::lerp(first, last, a_factor);
					} else {
						value = a_factor > 0.5f ? last : first;
					}
				};
				(apply(fields), ...);
			},
				this->_schema.fields);
			_previous = a_previous;
			_current = a_current;
			_factor = a_factor;
			_initialized = true;
			_live = result;
			return result;
		}

	private:
		Settings _start{}, _live{};
		std::string _previous, _current, _enginePrevious;
		float _factor = 1;
		bool _initialized = false;
	};
}
