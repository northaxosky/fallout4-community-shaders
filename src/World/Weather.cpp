#include "World/Weather.h"

#include "RE/B/BGSShaderParticleGeometryData.h"
#include "RE/S/Sky.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <utility>

namespace cs::engine
{
	WeatherSnapshot SnapshotWeather() noexcept
	{
		WeatherSnapshot s;
		auto* sky = RE::Sky::GetSingleton();
		if (!sky)
			return s;
		s.current = sky->currentWeather;
		s.previous = sky->lastWeather;
		s.transitionPct = std::clamp(sky->currentWeatherPct, 0.0f, 1.0f);
		return s;
	}

	float RainDensity(const RE::TESWeather* a_weather) noexcept
	{
		using Particles = RE::BGSShaderParticleGeometryData;
		const auto* particles = a_weather ? a_weather->precipitationData : nullptr;
		if (!particles || particles->data.size() <= Particles::kParticleDensity ||
			particles->data[Particles::kType].u != std::to_underlying(Particles::ParticleType::kRain))
			return 0.0f;
		// The engine renders density 0 as 1.
		const float density = particles->data[Particles::kParticleDensity].f;
		return density == 0.0f ? 1.0f : density;
	}
}
