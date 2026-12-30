#include "WindFeature.h"

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/FrameState.h"
#include "Render/HookRegistry.h"
#include "Telemetry/Telemetry.h"
#include "World/Weather.h"

#include "RE/B/BSTimer.h"
#include "RE/S/Sky.h"
#include "RE/T/TESWeather.h"

#include <algorithm>

namespace cs::features
{
	namespace
	{
		// FO4: clear weather blows at 0.47 to 0.60, windy storms at 0.70.
		constexpr float kWindCalm = 0.7f;
		constexpr float kWindStorm = 1.0f;

		struct Sky_UpdateWind
		{
			static void thunk(RE::Sky* a_sky)
			{
				func(a_sky);
				WindFeature::GetSingleton()->OnWindUpdated(*a_sky);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		::Wind::Weather ReadWeather(const RE::TESWeather* a_weather)
		{
			if (!a_weather)
				return {};
			using Data = RE::TESWeather::WeatherData;
			using Flag = RE::TESWeather::WeatherDataFlags;
			const auto raw = [&](Data a_index) {
				return static_cast<std::uint8_t>(a_weather->weatherData[static_cast<std::size_t>(a_index)]);
			};
			const auto has = [flags = raw(Data::kFlags)](Flag a_flag) {
				return (flags & static_cast<std::uint8_t>(a_flag)) != 0;
			};
			// FO4: the snow flag marks its dust and radiation storms.
			return {
				.windSpeed = raw(Data::kWindSpeed) / 255.0f,
				.rainy = has(Flag::kRainy),
				.snowy = has(Flag::kSnow),
				.cloudy = has(Flag::kCloudy)
			};
		}
	}

	WindFeature* WindFeature::GetSingleton()
	{
		static WindFeature instance;
		return &instance;
	}

	void WindFeature::Load()
	{
		static bool installed = false;
		if (!engine::EnsureDetourInstalled<Sky_UpdateWind>(installed, RE::ID::Sky::UpdateWind, "Sky::UpdateWind")) {
			FailLoad("Wind hook failed to install.");
			return;
		}
		::Wind::SetStormTuning({ .windCalm = kWindCalm, .windStorm = kWindStorm });
	}

	void WindFeature::ApplySettings() const
	{
		::Wind::SetGustTuning({ .frequency = _settings.GustFrequency });
		::Wind::SetShiftTuning({ .enabled = _settings.Shifts,
			.turbulence = _settings.Turbulence,
			.turnChance = _settings.TurnChance,
			.maxAngle = _settings.MaxAngle,
			.snapMix = _settings.SnapMix,
			.lulls = _settings.Lulls,
			.smoothing = _settings.Smoothing });
	}

	void WindFeature::OnWindUpdated(const RE::Sky& a_sky)
	{
		// FO4: grass, near trees, cables and their shadows all read this angle.
		static const REL::Relocation<float*> shaderAngle{ RE::ID::Sky::ShaderWindAngle };
		if (!IsEnabled()) {
			*shaderAngle = a_sky.windAngle;
			return;
		}

		const auto frame = render::GetFrameState();
		if (frame.engineFrame != _frame) {
			_frame = frame.engineFrame;
			const auto* timer = RE::BSTimer::GetSingleton();
			if (timer && !frame.paused && !frame.mainOrLoading)
				_seconds += std::max(timer->delta, 0.0f);
		}

		ApplySettings();
		const auto weather = engine::SnapshotWeather();
		::Wind::SkyState state{
			.windAngle = a_sky.windAngle,
			.windSpeed = a_sky.windSpeed,
			.weather = ReadWeather(weather.current),
			.weatherPct = weather.transitionPct
		};
		if (weather.previous)
			state.lastWeather = ReadWeather(weather.previous);
		::Wind::Update(state, _seconds);

		const auto& wind = ::Wind::Get();
		*shaderAngle = wind.angle;
		std::scoped_lock lock(_statusMutex);
		_status = wind;
	}

	::Wind::Ambient WindFeature::GetStatus() const
	{
		std::scoped_lock lock(_statusMutex);
		return _status;
	}

	void WindFeature::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		const auto wind = GetStatus();
		a_sink.Field("angle", wind.angle)
			.Field("base_angle", wind.baseAngle)
			.Field("speed", wind.speed)
			.Field("storminess", wind.storminess)
			.Field("rain", wind.rain)
			.Field("dust", wind.snow)
			.Field("gust", wind.gust)
			.Field("turn", wind.turn);
	}

	void WindFeature::DrawSettings()
	{
		constexpr float kDegrees = 57.29578f;
		const auto wind = GetStatus();
		dmui::ui::Text("Shared wind: angle %.0f deg   speed %.2f   storminess %.2f   gust %.2f", wind.angle * kDegrees, wind.speed, wind.storminess, wind.gust);
		dmui::ui::Text("Storm shift: %+.0f deg   speed x%.2f   turn %.2f", wind.rawAngleOffset * kDegrees, wind.rawSpeedScale, wind.turn);

		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		constexpr auto clamped = dmui::ui::SliderFlags::kAlwaysClamp;
		if (const ui::Section section{ "wind-gusts", "Gusts" }; section)
			field(&Settings::GustFrequency, { .format = "%.2f", .flags = clamped });
		if (const ui::Section section{ "wind-shifts", "Storm Wind Shifts" }; section) {
			field(&Settings::Shifts);
			dmui::ui::BeginDisabled(!_live.Draft().Shifts);
			field(&Settings::Turbulence, { .format = "%.2f", .flags = clamped });
			field(&Settings::TurnChance, { .format = "%.2f", .flags = clamped });
			field(&Settings::MaxAngle, { .format = "%.0f deg", .flags = clamped });
			field(&Settings::SnapMix, { .format = "%.2f", .flags = clamped });
			field(&Settings::Lulls, { .format = "%.2f", .flags = clamped });
			field(&Settings::Smoothing, { .format = "%.1f s", .flags = clamped });
			dmui::ui::EndDisabled();
		}
	}

	namespace
	{
		cs::AutoRegister<WindFeature> _autoRegister;
	}
}
