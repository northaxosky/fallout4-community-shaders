#include "WindFeature.h"

#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameState.h"
#include "Render/HookRegistry.h"
#include "Telemetry/Telemetry.h"
#include "World/Sky.h"
#include "World/Weather.h"

#include "RE/B/BSTimer.h"
#include "RE/S/Sky.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <optional>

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

		std::optional<::Wind::Weather> ReadWeather(const RE::TESWeather* a_weather)
		{
			if (!a_weather)
				return std::nullopt;
			using Data = RE::TESWeather::WeatherData;
			using Flag = RE::TESWeather::WeatherDataFlags;
			const auto has = [flags = engine::GetWeatherByte(*a_weather, Data::kFlags)](Flag a_flag) {
				return (flags & static_cast<std::uint8_t>(a_flag)) != 0;
			};
			// FO4: the snow flag marks its dust and radiation storms.
			return ::Wind::Weather{
				.windSpeed = engine::GetWeatherByte(*a_weather, Data::kWindSpeed) / 255.0f,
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
		if (!engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Wind shader contribution registration failed.");
			return;
		}
		::Wind::SetStormTuning({ .windCalm = kWindCalm, .windStorm = kWindStorm });
	}

	void WindFeature::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		_grass.CreateResources();
		_resourcesReady.store(true, std::memory_order_release);
	}

	bool WindFeature::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!_resourcesReady.load(std::memory_order_acquire)) {
			a_error = "the grass wind buffer is unavailable";
			return false;
		}
		return RequireSharedData(a_error, "b7 carries no grass wind switch");
	}

	void WindFeature::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		if (!_injectionsOperational.load(std::memory_order_acquire) || !engine::IsFullSky())
			return;
		const auto frame = engine::GetFrameCount();
		std::scoped_lock lock(_mutex);
		if (frame != _grassFrame) {
			const auto camera = engine::GetCapturedWorldCameraRecord(frame);
			if (!camera)
				return;
			_grassFrame = frame;
			_grass.Update(_settings, _seconds, { camera->PosAdjust.x, camera->PosAdjust.y });
		}
		_grass.WriteSharedData(a_fo4);
	}

	void WindFeature::Prepass()
	{
		if (!IsEnabled() || !_injectionsOperational.load(std::memory_order_acquire))
			return;
		if (auto* context = engine::GetImmediateContext()) {
			std::scoped_lock lock(_mutex);
			_grass.Bind(context);
		}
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
		// Without a full sky the engine sets the angle itself.
		if (!engine::IsFullSky())
			return;
		// FO4: grass, near trees, cables and their shadows all read this angle.
		static const REL::Relocation<float*> shaderAngle{ RE::ID::Sky::ShaderWindAngle };
		if (!IsEnabled()) {
			*shaderAngle = a_sky.windAngle;
			return;
		}

		std::scoped_lock lock(_mutex);
		const auto frame = render::GetFrameState();
		if (frame.engineFrame != _frame) {
			_frame = frame.engineFrame;
			const auto* timer = RE::BSTimer::GetSingleton();
			if (timer && !frame.paused && !frame.mainOrLoading)
				_seconds += std::max(timer->delta, 0.0f);
		}

		ApplySettings();
		const auto weather = engine::SnapshotWeather();
		::Wind::Update({ .windAngle = a_sky.windAngle,
						   .windSpeed = a_sky.windSpeed,
						   .weather = ReadWeather(weather.current),
						   .lastWeather = ReadWeather(weather.previous),
						   .weatherPct = weather.transitionPct },
			_seconds);
		*shaderAngle = ::Wind::Get().angle;
	}

	WindFeature::Status WindFeature::GetStatus() const
	{
		std::scoped_lock lock(_mutex);
		return { ::Wind::Get(), ::Wind::GetCameraGust() };
	}

	void WindFeature::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		const auto [wind, cameraGust] = GetStatus();
		a_sink.Field("angle", wind.angle)
			.Field("base_angle", wind.baseAngle)
			.Field("speed", wind.speed)
			.Field("storminess", wind.storminess)
			.Field("rain", wind.rain)
			.Field("dust", wind.snow)
			.Field("gust", wind.gust)
			.Field("camera_gust", cameraGust)
			.Field("grass_operational", _injectionsOperational.load(std::memory_order_relaxed))
			.Field("turn", wind.turn);
	}

	void WindFeature::DrawSettings()
	{
		constexpr float kDegrees = 57.29578f;
		const auto [wind, cameraGust] = GetStatus();
		ui::DrawTextField({ "shared-wind", { .label = "Shared wind" } },
			std::format("angle {:.0f} deg   speed {:.2f}   storminess {:.2f}   gust {:.2f}", wind.angle * kDegrees, wind.speed, wind.storminess, cameraGust));
		ui::DrawTextField({ "storm-shift", { .label = "Storm shift" } },
			std::format("{:+.0f} deg   speed x{:.2f}   turn {:.2f}", wind.rawAngleOffset * kDegrees, wind.rawSpeedScale, wind.turn));

		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "wind-gusts", { .title = "Gusts" } }; section)
			field(&Settings::GustFrequency, { .format = "%.2f", .clamp = true });
		if (const ui::Section section{ "wind-shifts", { .title = "Storm Wind Shifts" } }; section) {
			field(&Settings::Shifts);
			const ui::Disabled disabled{ !_live.Draft().Shifts };
			field(&Settings::Turbulence, { .format = "%.2f", .clamp = true });
			field(&Settings::TurnChance, { .format = "%.2f", .clamp = true });
			field(&Settings::MaxAngle, { .format = "%.0f deg", .clamp = true });
			field(&Settings::SnapMix, { .format = "%.2f", .clamp = true });
			field(&Settings::Lulls, { .format = "%.2f", .clamp = true });
			field(&Settings::Smoothing, { .format = "%.1f s", .clamp = true });
		}
		if (const ui::Section section{ "wind-grass", { .title = "Grass" } }; section) {
			field(&Settings::WindGustStrength, { .format = "%.2f", .clamp = true });
			field(&Settings::WindGustFront);
			{
				const ui::Disabled disabled{ !_live.Draft().WindGustFront };
				field(&Settings::WindFrontSpeed, { .format = "%.0f", .clamp = true });
			}
			field(&Settings::WindFlutterStrength, { .format = "%.2f", .clamp = true });
			field(&Settings::WindFlutterSpeed, { .format = "%.1f", .clamp = true });
			field(&Settings::WindStormBoost, { .format = "%.2f", .clamp = true });
			field(&Settings::WindStormRipple, { .format = "%.2f", .clamp = true });
			field(&Settings::WindStormWaveSpeed, { .format = "%.2f", .clamp = true });
			field(&Settings::WindStormWaveVariation, { .format = "%.2f", .clamp = true });
		}
	}

	namespace
	{
		cs::AutoRegister<WindFeature> _autoRegister;
	}
}
