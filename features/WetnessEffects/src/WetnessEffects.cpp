#include "WetnessEffects.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameState.h"
#include "Render/GBufferViews.h"
#include "Render/HookRegistry.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/RenderHooks.h"
#include "Render/SharedData.h"
#include "Telemetry/Telemetry.h"
#include "World/LoadedCells.h"

#include "RE/N/NiAVObject.h"
#include "RE/T/TESWaterObject.h"
#include "RE/T/TESWaterSystem.h"

namespace cs::features
{
	namespace
	{
		struct WeatherWetness
		{
			float wetness = 0.0f;
			float raining = 0.0f;
		};

		// FO4: base-game rain SPGDs use density 7; Skyrim's full rain is 3.
		constexpr float kFullRainDensity = 7.0f;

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

		WeatherWetness SampleWeather() noexcept
		{
			const auto* scene = engine::GetWorldShadowSceneNode();
			if (!scene)
				return {};
			const auto* sky = RE::Sky::GetSingleton();
			// Old rain keeps falling while the engine fades to a clear weather.
			const float density = sky ? std::max(RainDensity(sky->currentWeather), RainDensity(sky->lastWeather)) : 0.0f;
			return { scene->wetness, std::clamp(density / kFullRainDensity, 0.0f, 1.0f) * scene->rainTransition };
		}

		// Center xy and half size of the loaded cells; interiors never fade.
		DirectX::XMFLOAT4 LoadedArea() noexcept
		{
			const auto cells = cs::engine::GetLoadedCells();
			return cells ? DirectX::XMFLOAT4{ cells->centerX, cells->centerY, cells->halfSize, 0.0f } : DirectX::XMFLOAT4{ 0.0f, 0.0f, 1e9f, 0.0f };
		}

		struct TESWaterSystem_UpdateWaterSystem
		{
			static void thunk(RE::TESWaterSystem* a_system, RE::BSCullingProcess* a_process)
			{
				// FO4: the rain flag also drives native wetness, so hide only meshes.
				if (a_system->lock.try_lock()) {
					const bool hidden = !a_system->ripplesActive || !WetnessEffects::GetSingleton()->ShowsVanillaRipples();
					for (const auto& water : a_system->water)
						if (water && water->waterRipplesObject)
							water->waterRipplesObject->SetAppCulled(hidden);
					a_system->lock.unlock();
				}
				func(a_system, a_process);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	WetnessEffects* WetnessEffects::GetSingleton()
	{
		static WetnessEffects instance;
		return &instance;
	}

	void WetnessEffects::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [](cs::engine::ShaderReplacementRegistration& a_registration) {
				using Target = cs::engine::ShaderInjectionTarget;
				// MRT2 alpha holds the rain scale, or the film of hair and skin.
				if (a_registration.targetId == Target::kBsdfLight || a_registration.targetId == Target::kDfTiledLighting)
					a_registration.bind = &cs::engine::BindGBufferEnvironmentView;
				else if (a_registration.targetId == Target::kBsdfComposite)
					a_registration.bind = [](ID3D11DeviceContext* a_context) {
						cs::engine::BindGBufferViews(a_context);
						cs::engine::BindGBufferEnvironmentView(a_context);
					};
			}) ||
			!cs::engine::RegisterPrepassHairFilm())
			FailLoad("Wetness Effects shader contribution registration failed.");
		// Unowned: the game's values return even if this feature stops running.
		if (!cs::engine::RegisterPostWorldRender([this] {
				_nativeWetness.reset();
				_nativeRain.reset();
			}))
			FailLoad("Wetness Effects world render registration failed.");
		static bool ripplesInstalled = false;
		if (!cs::engine::EnsureDetourInstalled<TESWaterSystem_UpdateWaterSystem>(ripplesInstalled, RE::ID::TESWaterSystem::UpdateWaterSystem, "TESWaterSystem::UpdateWaterSystem"))
			FailLoad("Wetness Effects water ripple hook failed to install.");
	}

	float WetnessEffects::PuddleCurve::Update(float a_wetness) noexcept
	{
		if (a_wetness > _previous) {
			_drying = false;
			_puddle = std::max(_puddle, a_wetness * a_wetness);
		} else if (a_wetness < _previous) {
			if (!_drying) {
				_drying = true;
				_peakWetness = _previous;
				_peakPuddle = _puddle;
			}
			// Upstream's drying curve, scaled from the peak so it continues the rise.
			_puddle = _peakPuddle * std::pow(a_wetness / _peakWetness, 0.25f);
		}
		_previous = a_wetness;
		return _puddle;
	}

	void WetnessEffects::Prepass()
	{
		if (!render::GetFrameState().paused)
			_time += render::GetRealTimeDelta();
		if (!IsEnabled())
			return;
		const auto weather = SampleWeather();
		const auto& [wetness, puddle, rain] = _overrides;
		_wetness.store(wetness.Get().value_or(weather.wetness), std::memory_order_relaxed);
		_raining.store(rain.Get().value_or(weather.raining), std::memory_order_relaxed);
		_puddleWetness.store(puddle.Get().value_or(_puddleCurve.Update(weather.wetness)), std::memory_order_relaxed);
		// FO4: distant land and native wet draws read these after this callback.
		auto* scene = engine::GetWorldShadowSceneNode();
		if (scene && wetness.Get())
			_nativeWetness.emplace(scene->wetness, std::min(*wetness.Get(), 1.0f));
		if (scene && rain.Get())
			_nativeRain.emplace(scene->rainTransition, *rain.Get());
	}

	void WetnessEffects::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		if (!_injectionsOperational.load(std::memory_order_acquire))
			return;
		const bool enabled = _settings.EnableWetnessEffects;
		const float raining = enabled ? _raining.load(std::memory_order_relaxed) : 0.0f;
		const float interval = _settings.RaindropInterval;
		// Upstream fills OcclusionViewProj; no shader reads it.
		a_feature.wetnessEffectsSettings = {
			.Time = static_cast<float>(_time),
			.Raining = raining,
			.Wetness = enabled ? _wetness.load(std::memory_order_relaxed) : 0.0f,
			.PuddleWetness = enabled ? _puddleWetness.load(std::memory_order_relaxed) : 0.0f,
			.EnableWetnessEffects = enabled ? 1u : 0u,
			.MaxRainWetness = _settings.MaxRainWetness,
			.MaxPuddleWetness = _settings.MaxPuddleWetness,
			.MaxShoreWetness = enabled ? _settings.MaxShoreWetness : 0.0f,
			.ShoreRange = _settings.ShoreRange,
			.PuddleRadius = _settings.PuddleRadius,
			.PuddleMaxAngle = _settings.PuddleMaxAngle,
			.PuddleMinWetness = _settings.PuddleMinWetness,
			.MinRainWetness = _settings.MinRainWetness,
			.SkinWetness = _settings.SkinWetness,
			.EnableRaindropFx = _settings.EnableRaindropFx ? 1u : 0u,
			.EnableSplashes = _settings.EnableSplashes ? 1u : 0u,
			.EnableRipples = _settings.EnableRipples ? 1u : 0u,
			.RaindropFxRange = _settings.RaindropFxRange,
			.RaindropGridSizeRcp = 1.0f / _settings.RaindropGridSize,
			.RaindropIntervalRcp = 1.0f / interval,
			.RaindropChance = _settings.RaindropChance * raining * raining,
			.SplashesLifetime = _settings.SplashesLifetime,
			.SplashesStrength = _settings.SplashesStrength,
			.SplashesMinRadius = _settings.SplashesMinRadius,
			.SplashesMaxRadius = _settings.SplashesMaxRadius,
			.RippleStrength = _settings.RippleStrength,
			.RippleRadius = _settings.RippleRadius,
			.RippleBreadth = _settings.RippleBreadth,
			// Upstream's slider caps the lifetime at the interval.
			.RippleLifetimeRcp = interval / std::clamp(_settings.RippleLifetime, 1e-3f, interval),
			.WallRainDensity = _settings.WallRainDensity,
			.WallRainDropSize = _settings.WallRainDropSize,
			.WallRainSpeed = _settings.WallRainSpeed,
			.WallRainLayering = _settings.WallRainLayering,
			.WallRainNormalStrength = _settings.WallRainNormalStrength,
			.WallRainWetness = _settings.WallRainWetness,
			.WallRainDarkening = _settings.WallRainDarkening,
			.EnableWallRain = _settings.EnableWallRain ? 1u : 0u,
			.WallRainTrailLength = _settings.WallRainTrailLength,
			.LoadedArea = LoadedArea()
		};
	}

	void WetnessEffects::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed))
			.Field("wetness", static_cast<double>(_wetness.load(std::memory_order_relaxed)))
			.Field("raining", static_cast<double>(_raining.load(std::memory_order_relaxed)))
			.Field("puddle_wetness", static_cast<double>(_puddleWetness.load(std::memory_order_relaxed)));
	}

	bool WetnessEffects::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no wetness settings");
	}

	void WetnessEffects::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "wetness-general", "Wetness Effects" }; section) {
			field(&Settings::EnableWetnessEffects);
			field(&Settings::MaxRainWetness, { .format = "%.2f" });
			field(&Settings::MaxPuddleWetness, { .format = "%.2f" });
			field(&Settings::MaxShoreWetness, { .format = "%.2f" });
		}
		if (const ui::Section section{ "wetness-raindrops", "Raindrop Effects" }; section) {
			field(&Settings::EnableRaindropFx);
			field(&Settings::EnableSplashes);
			field(&Settings::EnableRipples);
			field(&Settings::EnableVanillaRipples);
			field(&Settings::RaindropFxRange, { .format = "%.0f units" });
			field(&Settings::RaindropGridSize, { .format = "%.1f units" });
			field(&Settings::RaindropInterval, { .format = "%.1f sec" });
			field(&Settings::RaindropChance, { .format = "%.2f" });
		}
		if (const ui::Section section{ "wetness-splashes", "Splashes" }; section) {
			field(&Settings::SplashesStrength, { .format = "%.2f" });
			field(&Settings::SplashesMinRadius, { .format = "%.2f" });
			field(&Settings::SplashesMaxRadius, { .format = "%.2f" });
			field(&Settings::SplashesLifetime, { .format = "%.1f" });
		}
		if (const ui::Section section{ "wetness-ripples", "Ripples" }; section) {
			field(&Settings::RippleStrength, { .format = "%.2f" });
			field(&Settings::RippleRadius, { .format = "%.2f" });
			field(&Settings::RippleBreadth, { .format = "%.2f" });
			field(&Settings::RippleLifetime, { .format = "%.2f sec" });
		}
		if (const ui::Section section{ "wetness-rain-flow", "Surface Rain Flow" }; section) {
			field(&Settings::EnableWallRain);
			field(&Settings::WallRainDensity, { .format = "%.2f" });
			field(&Settings::WallRainDropSize, { .format = "%.2f" });
			field(&Settings::WallRainTrailLength, { .format = "%.2f" });
			field(&Settings::WallRainSpeed, { .format = "%.2f" });
			field(&Settings::WallRainLayering, { .format = "%.2f" });
			field(&Settings::WallRainNormalStrength, { .format = "%.2f" });
			field(&Settings::WallRainWetness, { .format = "%.2f" });
			field(&Settings::WallRainDarkening, { .format = "%.2f" });
		}
		if (const ui::Section section{ "wetness-advanced", "Advanced" }; section) {
			field(&Settings::MinRainWetness, { .format = "%.2f" });
			field(&Settings::SkinWetness, { .format = "%.2f" });
			field(&Settings::ShoreRange);
			field(&Settings::PuddleRadius, { .format = "%.2f" });
			field(&Settings::PuddleMaxAngle, { .format = "%.2f" });
			field(&Settings::PuddleMinWetness, { .format = "%.2f" });
		}
	}

	namespace
	{
		cs::AutoRegister<WetnessEffects> _autoRegister;
	}
}
