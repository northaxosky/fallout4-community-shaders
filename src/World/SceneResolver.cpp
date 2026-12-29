#include "World/SceneResolver.h"

#include "Feature.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameState.h"
#include "World/FormKey.h"
#include "World/Weather.h"

#include "RE/P/PlayerCharacter.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWeather.h"

#include <memory>
#include <unordered_map>

namespace cs::scene
{
	namespace
	{
		class Resolver
		{
		public:
			void Update()
			{
				ReadState();
				for (auto* feature : FeatureManager::Get().GetAll()) {
					auto* live = feature->GetLiveSettings();
					if (!live)
						continue;
					Applied inputs{ _state, live->overrides.Revision(), live->Version(), live->overrides.HasEnabled() };
					auto& applied = _applied[live];
					if (applied == inputs || (!inputs.enabled && !applied.enabled))
						continue;
					FeatureManager::Get().RunRuntimeCallback(*feature, "ApplyScene", [&] {
						live->ApplyScene(live->overrides.Resolve(_state, live->SceneBase()));
					});
					applied = std::move(inputs);
				}
			}

		private:
			struct Applied
			{
				State state;
				std::uint32_t revision = 0;
				std::uint32_t version = 0;
				bool enabled = false;

				bool operator==(const Applied&) const = default;
			};

			void ReadState()
			{
				const auto* player = RE::PlayerCharacter::GetSingleton();
				const auto* cell = player ? player->GetParentCell() : nullptr;
				_state.active = cell && !render::GetFrameState().mainOrLoading;
				_state.interior = cell && cell->IsInterior();
				ReadWeather();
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
			std::unordered_map<const settings::LiveSettingsAccess*, Applied> _applied;
		};
	}

	void InstallResolver()
	{
		render::RegisterPostSwap([resolver = std::make_shared<Resolver>()] { resolver->Update(); });
	}
}
