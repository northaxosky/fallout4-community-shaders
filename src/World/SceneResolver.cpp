#include "World/SceneResolver.h"

#include "Feature.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameState.h"
#include "World/Climate.h"
#include "World/EditorIDs.h"
#include "World/FormKey.h"
#include "World/GameTime.h"
#include "World/Location.h"
#include "World/Weather.h"

#include "RE/B/BGSLocation.h"
#include "RE/S/Setting.h"
#include "RE/S/Sky.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESRegion.h"
#include "RE/T/TESWeather.h"
#include "RE/T/TESWorldSpace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <functional>
#include <unordered_map>

namespace cs::scene
{
	namespace
	{
		Transitions g_transitions;

		using PeriodHours = std::array<float, kPeriods.size()>;

		// Used without a climate, or when its timing leaves a period empty.
		constexpr PeriodHours kFallbackStarts{ 5.0f, 7.5f, 10.0f, 16.0f, 18.5f, 21.0f };
		// Where a period's blend sits around its start, in blend lengths.
		constexpr PeriodHours kBlendOffsets{ 0.5f, 0.0f, -0.5f, 0.5f, 0.0f, -0.5f };

		PeriodHours GetPeriodStarts()
		{
			const auto* sky = RE::Sky::GetSingleton();
			if (!sky || !sky->currentClimate)
				return kFallbackStarts;
			const auto timing = engine::climate::GetTiming(*sky->currentClimate);
			// Retried until the game settings exist.
			static const RE::Setting* extensionSetting = nullptr;
			if (auto* collection = RE::GameSettingCollection::GetSingleton(); collection && !extensionSetting)
				extensionSetting = collection->GetSetting("fDaytimeColorExtension");
			const float extension = extensionSetting ? extensionSetting->GetFloat() : 0.5f;
			const float nightEnd = std::max(timing.sunrise.begin * engine::climate::kHoursPerTimingUnit - extension, 0.0f);
			const float dayStart = timing.sunrise.end * engine::climate::kHoursPerTimingUnit;
			const float dayEnd = timing.sunset.begin * engine::climate::kHoursPerTimingUnit;
			const float nightStart = std::min(timing.sunset.end * engine::climate::kHoursPerTimingUnit + extension, 23.99f);
			const PeriodHours starts{ nightEnd, (nightEnd + dayStart) * 0.5f, dayStart, dayEnd, (dayEnd + nightStart) * 0.5f, nightStart };
			const bool valid = std::ranges::adjacent_find(starts, std::greater_equal<>{}) == starts.end();
			return valid ? starts : kFallbackStarts;
		}

		// Night runs past 24.
		float PeriodEnd(const PeriodHours& a_starts, std::size_t a_index)
		{
			return a_index + 1 < a_starts.size() ? a_starts[a_index + 1] : a_starts.front() + 24.0f;
		}

		PeriodHours GetPeriodShares(float a_hour)
		{
			auto starts = GetPeriodStarts();
			// Every period keeps room for a whole blend.
			float blend = g_transitions.periodHours;
			for (std::size_t i = 0; i < starts.size(); ++i) {
				const float needed = 1.0f + kBlendOffsets[i] - kBlendOffsets[(i + 1) % starts.size()];
				if (needed > 0.0f)
					blend = std::min(blend, (PeriodEnd(starts, i) - starts[i]) / needed);
			}
			for (std::size_t i = 0; i < starts.size(); ++i)
				starts[i] += kBlendOffsets[i] * blend;

			PeriodHours shares{};
			float hour = a_hour - blend * 0.5f;
			if (hour < starts.front())
				hour += 24.0f;
			std::size_t index = starts.size() - 1;
			while (index > 0 && hour < starts[index])
				--index;
			const float left = PeriodEnd(starts, index) - hour;
			const float share = left >= blend ? 1.0f : Ease(left / blend, g_transitions.ease);
			shares[(index + 1) % shares.size()] = 1.0f - share;
			shares[index] = share;
			return shares;
		}

		class Resolver
		{
		public:
			const Resolved& Get(const settings::LiveSettingsAccess& a_live) { return _applied[&a_live].resolved; }

			void Update()
			{
				Advance();
				ReadState();
				for (auto* feature : FeatureManager::Get().GetAll()) {
					if (auto* live = feature->GetLiveSettings())
						Update(*feature, *live);
				}
			}

		private:
			struct Inputs
			{
				State state;
				std::uint32_t revision = 0;
				std::uint32_t version = 0;
				bool enabled = false;

				bool operator==(const Inputs&) const = default;
			};
			// A value on its way from the one the last location left.
			struct Move
			{
				settings::Value from;
				float start = 0.0f;
				// The place's own length.
				std::optional<float> seconds;
			};
			struct Applied
			{
				Inputs inputs;
				Resolved resolved;
				std::map<std::string, Move, std::less<>> moves;
			};

			void Update(Feature& a_feature, settings::LiveSettingsAccess& a_live)
			{
				if (a_live.resolvesOwnScenes)
					return;
				const auto& overrides = a_live.overrides;
				const bool enabled = overrides.HasEnabled();
				auto& applied = _applied[&a_live];
				if (!enabled && !applied.inputs.enabled && applied.moves.empty())
					return;
				Inputs inputs{ _state, overrides.Revision(), a_live.Version(), enabled };
				if (inputs == applied.inputs && applied.moves.empty())
					return;
				const auto base = a_live.SceneBase();
				auto resolved = overrides.Resolve(_state, base);
				if (_state.locations != applied.inputs.state.locations)
					StartMoves(applied, resolved, base);
				AdvanceMoves(applied, resolved, base);
				FeatureManager::Get().RunRuntimeCallback(a_feature, "ApplyScene", [&] { a_live.ApplyScene(resolved.values); });
				applied.inputs = std::move(inputs);
				applied.resolved = std::move(resolved);
			}

			static const settings::Value& ValueOf(const Resolved& a_resolved, const Values& a_base, const std::string& a_key)
			{
				const auto found = a_resolved.values.find(a_key);
				return found != a_resolved.values.end() ? found->second : a_base.at(a_key);
			}

			void StartMoves(Applied& a_applied, const Resolved& a_resolved, const Values& a_base) const
			{
				if (!_walked) {
					a_applied.moves.clear();
					return;
				}
				// The place entered sets the length, else the one left.
				auto located = a_resolved.located;
				located.insert(a_applied.resolved.located.begin(), a_applied.resolved.located.end());
				for (const auto& [key, seconds] : located) {
					// Mid-move this is the moving value, so turning back never jumps.
					const auto& from = ValueOf(a_applied.resolved, a_base, key);
					if (CanBlend(from) && from != ValueOf(a_resolved, a_base, key))
						a_applied.moves.insert_or_assign(key, Move{ from, _time, seconds });
				}
			}

			void AdvanceMoves(Applied& a_applied, Resolved& a_resolved, const Values& a_base) const
			{
				std::erase_if(a_applied.moves, [&](const auto& a_move) {
					const auto& [key, move] = a_move;
					const float elapsed = _time - move.start;
					const float seconds = move.seconds.value_or(g_transitions.locationSeconds);
					if (elapsed >= seconds)
						return true;
					a_resolved.values.insert_or_assign(key, Blend(move.from, ValueOf(a_resolved, a_base, key), Ease(elapsed / seconds, g_transitions.ease)));
					return false;
				});
			}

			void Advance()
			{
				const auto now = std::chrono::steady_clock::now();
				if (!render::GetFrameState().paused)
					_time += std::chrono::duration<float>(now - _lastUpdate).count();
				_lastUpdate = now;
			}

			void ReadState()
			{
				const bool loading = render::GetFrameState().mainOrLoading;
				const auto where = loading ? engine::Whereabouts{} : engine::GetWhereabouts();
				_walked = false;
				// The player has no cell for a frame while crossing into the next.
				if (!where.cell && !loading)
					return;
				const bool wasExterior = _state.active && !_state.interior;
				_state.active = where.cell != nullptr;
				_state.interior = where.cell && where.cell->IsInterior();
				_state.periods = GetPeriodShares(engine::GetGameHour().value_or(12.0f));
				ReadWeather();

				const auto id = [](const RE::TESForm* a_form) { return a_form ? a_form->GetFormID() : 0; };
				const std::array place{ id(where.worldspace), id(where.region), id(where.location), id(where.cell) };
				if (place == _place)
					return;
				// Anything behind a loading screen is in place at once.
				_walked = wasExterior && where.worldspace && place[0] == _place[0];
				_place = place;
				_state.locations.clear();
				for (const auto* form : engine::GetLocationTargets(where)) {
					if (auto key = engine::FormKey(form); !key.empty())
						_state.locations.push_back(std::move(key));
				}
			}

			void ReadWeather()
			{
				const auto weather = engine::SnapshotWeather();
				_state.weatherPct = weather.transitionPct;
				if (weather.current != _weather) {
					_weather = weather.current;
					_previousWeather = nullptr;
					_state.weather = engine::FormKey(_weather);
					_state.previousWeather.clear();
				}
				// The engine clears it before the transition ends.
				if (weather.previous && weather.previous != _previousWeather) {
					_previousWeather = weather.previous;
					_state.previousWeather = engine::FormKey(_previousWeather);
				}
			}

			State _state;
			const RE::TESWeather* _weather = nullptr;
			const RE::TESWeather* _previousWeather = nullptr;
			std::array<RE::TESFormID, 4> _place{};
			bool _walked = false;
			// Seconds the game ran, menus excluded.
			float _time = 0.0f;
			std::chrono::steady_clock::time_point _lastUpdate = std::chrono::steady_clock::now();
			std::unordered_map<const settings::LiveSettingsAccess*, Applied> _applied;
		};

		Resolver& GetResolver()
		{
			static Resolver resolver;
			return resolver;
		}
	}

	std::string DescribeEntry(Layer a_layer, std::string_view a_key)
	{
		if (a_layer == Layer::kInterior)
			return "Interior";
		const auto [target, periodKey] = SplitKey(a_key);
		const auto period = std::ranges::find(kPeriods, periodKey);
		const std::string time = period != kPeriods.end() ? kPeriodNames[static_cast<std::size_t>(period - kPeriods.begin())] : "";
		if (a_layer == Layer::kTimeOfDay)
			return "Time of day: " + time;
		const auto* form = engine::LookupFormKey(target);
		const bool weather = a_layer == Layer::kWeather;
		const auto name = !form   ? std::string(target) :
		                  weather ? engine::DescribeForm(form) :
		                            engine::DescribeLocationTarget(*form);
		return std::format("{}: {}{}{}", weather ? "Weather" : "Location", name, time.empty() ? "" : ", ", time);
	}

	const Resolved& GetResolved(const settings::LiveSettingsAccess& a_live)
	{
		return GetResolver().Get(a_live);
	}

	float GetPeriodMiddle(std::size_t a_period)
	{
		const auto starts = GetPeriodStarts();
		return std::fmod((starts[a_period] + PeriodEnd(starts, a_period)) * 0.5f, 24.0f);
	}

	std::size_t GetPeriodAt(float a_hour)
	{
		const auto shares = GetPeriodShares(a_hour);
		return static_cast<std::size_t>(std::ranges::max_element(shares) - shares.begin());
	}

	void SetTransitions(const Transitions& a_transitions)
	{
		g_transitions = a_transitions;
	}

	float Ease(float a_linear, float a_ease)
	{
		const float progress = std::clamp(a_linear, 0.0f, 1.0f);
		const float smoother = progress * progress * progress * (progress * (progress * 6.0f - 15.0f) + 10.0f);
		return std::lerp(progress, smoother, a_ease);
	}

	void InstallResolver()
	{
		render::RegisterPostSwap([] { GetResolver().Update(); });
	}
}
