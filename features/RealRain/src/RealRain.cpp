#include "RealRain.h"

#include <DearModdingUI/Client.h>
#include <DirectXTex.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <utility>
#include <vector>

#include "LightLimitFix.h"
#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "RainPass.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameState.h"
#include "Render/HookRegistry.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SharedDataLayout.h"
#include "Render/SkyReflectionCube.h"
#include "Render/SubstrateSlots.h"
#include "Sidecar/InverseSquareMath.h"
#include "Skylighting.h"
#include "Telemetry/Telemetry.h"
#include "World/Weather.h"

#include "RE/B/BGSShaderParticleGeometryData.h"
#include "RE/B/BSGeometry.h"
#include "RE/B/BSParticleShaderCubeEmitter.h"
#include "RE/B/BSTimer.h"
#include "RE/P/Precipitation.h"
#include "RE/S/ShadowSceneNode.h"
#include "RE/S/Sky.h"
#include "RE/T/TESWaterSystem.h"
#include "RE/T/TESWeather.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.realrain");

		constexpr const wchar_t* kRaindropsPath = L"Data\\Shaders\\RealRain\\Raindrops.png";

		constexpr float kUnitsToMeters = 0.01428f;
		constexpr float kMetersToUnits = 1.0f / kUnitsToMeters;
		// Side of the rain volume Drop Density counts, in meters.
		constexpr float kReferenceBoxSize = 18.5f;
		constexpr float kMaxDensity = static_cast<float>(RE::BSParticleShaderCubeEmitter::kMaxPasses);
		// Frames the drops may go undrawn before the engine's rain returns.
		constexpr std::uint32_t kMaxUnboundFrames = 2;

		// FO4: weather winds run about twice Skyrim's, up to 1 in Nuka-World.
		constexpr float kWindShare = 0.5f;
		constexpr float kMaxWind = 0.25f;
		constexpr float kWindSpeedScale = 60.0f;
		// Winds, on upstream's scale, where gusts start and reach full strength.
		constexpr float kCalmWind = 0.08f;
		constexpr float kGustyWind = 0.23f;
		// Share of the gust sheets that are curtains at Curtain Amount 1.
		constexpr float kCurtainChance = 0.08f;

		constexpr float kMinLightSoftening = 49.0f;
		// FO4: puts a native light's half brightness where its curve has it.
		constexpr float kNativeSofteningShare = 0.27f;

		struct ComScope
		{
			ComScope() : initialized(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
			~ComScope()
			{
				if (initialized)
					CoUninitialize();
			}
			ComScope(const ComScope&) = delete;
			ComScope& operator=(const ComScope&) = delete;
			bool initialized;
		};

		winrt::com_ptr<ID3D11ShaderResourceView> LoadRaindrops(ID3D11Device* a_device, RealRainTexture::Footprint& a_footprint)
		{
			const ComScope com;
			DirectX::ScratchImage image;
			DX::ThrowIfFailed(DirectX::LoadFromWICFile(kRaindropsPath, DirectX::WIC_FLAGS_IGNORE_SRGB, nullptr, image));

			DirectX::ScratchImage rgba;
			const auto* source = image.GetImage(0, 0, 0);
			if (source->format != DXGI_FORMAT_R8G8B8A8_UNORM) {
				DX::ThrowIfFailed(DirectX::Convert(*source, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba));
				source = rgba.GetImage(0, 0, 0);
			}
			a_footprint = RealRainTexture::GetFootprint({ source->pixels, source->slicePitch }, source->width, source->height, source->rowPitch);

			DirectX::ScratchImage mips, compressed;
			DX::ThrowIfFailed(DirectX::GenerateMipMaps(image.GetImages(), image.GetImageCount(), image.GetMetadata(), DirectX::TEX_FILTER_DEFAULT, 0, mips));
			DX::ThrowIfFailed(DirectX::Compress(mips.GetImages(), mips.GetImageCount(), mips.GetMetadata(),
				DXGI_FORMAT_BC7_UNORM, DirectX::TEX_COMPRESS_BC7_QUICK, 1.0f, compressed));

			winrt::com_ptr<ID3D11ShaderResourceView> view;
			DX::ThrowIfFailed(DirectX::CreateShaderResourceView(a_device, compressed.GetImages(), compressed.GetImageCount(), compressed.GetMetadata(), view.put()));
			render::annotation::SetName(view.get(), "RealRain/Raindrops.SRV");
			return view;
		}

		struct WeatherRain
		{
			float density = 0.0f;  // 1 is the base game's full rain
			float storm = 0.0f;
		};

		WeatherRain GetRainOf(const RE::TESWeather* a_weather) noexcept
		{
			const float density = engine::RainDensity(a_weather);
			if (density <= 0.0f)
				return {};
			// Frequency 255 means no thunder or lightning.
			const auto thunder = engine::GetWeatherByte(*a_weather, RE::TESWeather::WeatherData::kThunderFreq);
			return { density / engine::kFullRainDensity, thunder != 255 ? 1.0f : 0.0f };
		}

		WeatherRain GetWeatherRain() noexcept
		{
			const auto weather = engine::SnapshotWeather();
			if (!weather.current)
				return { .density = 1.0f };
			const auto current = GetRainOf(weather.current);
			if (weather.transitionPct >= 1.0f || !weather.previous)
				return current;
			const auto previous = GetRainOf(weather.previous);
			return { std::lerp(previous.density, current.density, weather.transitionPct), std::lerp(previous.storm, current.storm, weather.transitionPct) };
		}

		float GetRainRate(const real_rain::Settings& a_settings, const WeatherRain& a_rain) noexcept
		{
			// FO4: storms have ordinary rain's density; Skyrim's have twice as much.
			return std::clamp(a_settings.RainRate * a_rain.density * (1.0f + a_rain.storm), real_rain::kMinRainRate, real_rain::kMaxRainRate);
		}

		struct WeatherWind
		{
			float angle = 0.0f;  // radians
			float speed = 0.0f;  // on upstream's 0 to 1 scale
		};

		WeatherWind GetWind() noexcept
		{
			const auto* sky = RE::Sky::GetSingleton();
			return sky ? WeatherWind{ sky->windAngle, std::min(sky->windSpeed * kWindShare, kMaxWind) } : WeatherWind{};
		}

		const RE::TESWeather* FindWeather(const RE::BSGeometry* a_geometry) noexcept
		{
			const auto* sky = RE::Sky::GetSingleton();
			const auto* precipitation = sky ? sky->precip : nullptr;
			if (!precipitation || !a_geometry)
				return nullptr;
			if (precipitation->precipParticleGeometry.get() == a_geometry)
				return sky->currentWeather;
			return precipitation->prevPrecipParticleGeometry.get() == a_geometry ? sky->lastWeather : nullptr;
		}

		struct UpdateShaderGeometry
		{
			static void thunk(RE::BSGeometry* a_geometry, RE::NiCamera* a_camera, float a_seconds, float a_boxSize,
				float a_density, float a_windSpeed, float a_windAngle)
			{
				if (const auto* emitter = rain_pass::GetRainEmitter(a_geometry))
					a_density = RealRain::GetSingleton()->Step(a_geometry, *emitter, a_seconds, a_boxSize, a_density);
				func(a_geometry, a_camera, a_seconds, a_boxSize, a_density, a_windSpeed, a_windAngle);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	RealRain* RealRain::GetSingleton()
	{
		static RealRain instance;
		return &instance;
	}

	void RealRain::Load()
	{
		if (!engine::RegisterFeatureShaderBindings(*this, [this](engine::ShaderReplacementRegistration& registration) {
				registration.bind = [this](ID3D11DeviceContext* a_context) { BindRain(a_context); };
			})) {
			FailLoad("Real Rain shader contribution registration failed.");
			return;
		}
		rain_pass::Install(*this, [](ID3D11DeviceContext* a_context, const RE::BSParticleShaderCubeEmitter& a_emitter) {
			GetSingleton()->DrawLayers(a_context, a_emitter);
		});
		if (!engine::RegisterSkyReflectionCubeConsumer(*this, "RealRain", [this] { return IsDrawing(); })) {
			FailLoad("Real Rain needs the sky reflection cube.");
			return;
		}
		static bool installed = false;
		if (!engine::EnsureDetourInstalled<UpdateShaderGeometry>(installed, RE::ID::BGSShaderParticleGeometryData::UpdateShaderGeometry,
				"BGSShaderParticleGeometryData::UpdateShaderGeometry"))
			FailLoad("Real Rain could not hook the rain update.");
	}

	void RealRain::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		try {
			D3D11_BLEND_DESC blendDesc{};
			blendDesc.RenderTarget[0] = {
				.BlendEnable = TRUE,
				.SrcBlend = D3D11_BLEND_SRC_ALPHA,
				.DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
				.BlendOp = D3D11_BLEND_OP_ADD,
				.SrcBlendAlpha = D3D11_BLEND_ONE,
				.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA,
				.BlendOpAlpha = D3D11_BLEND_OP_ADD,
				.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL
			};
			DX::ThrowIfFailed(a_device->CreateBlendState(&blendDesc, _alphaBlend.put()));
			render::annotation::SetName(_alphaBlend.get(), "RealRain/AlphaBlend");
			_raindrops = LoadRaindrops(a_device, _footprint);
			_layers.Create(a_device, _alphaBlend.get());
		} catch (const std::exception& e) {
			L->error("Real Rain resource creation failed: {}", e.what());
		}
	}

	bool RealRain::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!_raindrops || !_alphaBlend) {
			a_error = "the raindrop texture is unavailable";
			return false;
		}
		return RequireSharedData(a_error, "b6 carries no rain settings");
	}

	bool RealRain::CanDraw() const noexcept
	{
		return IsEnabled() && IsHealthy() && IsInjectionOperational() &&
		       _binds.load(std::memory_order_acquire) != 0 &&
		       render::GetFrameState().engineFrame - _boundFrame.load(std::memory_order_acquire) <= kMaxUnboundFrames;
	}

	float RealRain::Step(const RE::BSGeometry* a_geometry, const RE::BSParticleShaderCubeEmitter& a_emitter,
		float a_seconds, float a_boxSize, float a_density)
	{
		const auto rain = GetRainOf(FindWeather(a_geometry));
		_stepped = rain.density > 0.0f && a_boxSize > 0.0f && CanDraw();
		if (!_stepped)
			return a_density;

		// Two rains step in one frame while the weather changes.
		const auto frame = render::GetFrameState().engineFrame;
		if (std::exchange(_stepFrame, frame) != frame)
			AdvanceMotion(a_emitter, a_seconds, a_boxSize);

		// The weather's own density leaves only its fade in the argument.
		const float fade = a_density / (rain.density * engine::kFullRainDensity);
		const float boxShare = a_boxSize * kUnitsToMeters / kReferenceBoxSize;
		const float copies = RainModel::VolumeCopies(static_cast<float>(_settings.DropDensity), GetRainRate(_settings, rain)) * boxShare * boxShare * boxShare;
		const float density = std::min(fade * copies, kMaxDensity);

		const std::scoped_lock lock(_readoutMutex);
		_readout.densityIn = a_density;
		_readout.densityOut = density;
		_readout.copies = copies;
		return density;
	}

	void RealRain::AdvanceMotion(const RE::BSParticleShaderCubeEmitter& a_emitter, float a_seconds, float a_boxSize)
	{
		const float boxMeters = a_boxSize * kUnitsToMeters;
		_fall = RainModel::AdvanceFall(_fall, a_seconds, boxMeters);

		// Per real second, so the streaks follow a real shutter.
		const auto& engineWind = a_emitter.wind;
		if (const float real = render::GetRealTimeDelta(); real > 0.0f) {
			const float rate = a_seconds / real;
			_dropVelocity = { engineWind.x * rate, engineWind.y * rate, -RainModel::ReferenceFallSpeed() * kMetersToUnits * rate, 1.0f };
		}

		const auto camera = engine::GetCapturedWorldCameraRecord();
		const auto eye = camera ? camera->PosAdjust : DirectX::XMFLOAT4{};
		const float engineDrift = std::hypot(engineWind.x, engineWind.y) * kUnitsToMeters;
		const auto [angle, speed] = GetWind();
		_gustiness = _settings.Gusts ? _settings.WindGusts * std::clamp((speed - kCalmWind) / (kGustyWind - kCalmWind), 0.0f, 1.0f) : 0.0f;
		_wind = RainModel::MakeWind(angle, speed * kWindSpeedScale, _gustiness, static_cast<float>(_gusts.time));
		_gusts.Update(_wind, { .gustiness = _gustiness,
								 .seconds = a_seconds,
								 .eye = { eye.x * kUnitsToMeters, eye.y * kUnitsToMeters },
								 .engineDrift = engineDrift,
								 .windSensitivity = _settings.WindSensitivity,
								 .volumeSize = boxMeters });

		const std::scoped_lock lock(_readoutMutex);
		_readout.windSpeed = _wind.speed;
		_readout.windAngle = angle;
		_readout.engineDrift = engineDrift;
		_readout.addedDrift = std::hypot(_gusts.pushVelocity.x, _gusts.pushVelocity.y);
		_readout.gustiness = _gustiness;
		_readout.gustAtCamera = _gusts.atCamera;
	}

	void RealRain::SelectLights(const DirectX::XMFLOAT4& a_eye)
	{
		std::vector<RainModel::LightList::Candidate> candidates;
		if (auto* scene = engine::GetWorldShadowSceneNode()) {
			const auto consider = [&](const RE::NiPointer<RE::BSLight>& a_entry) {
				using Shape = RE::BSLight::Shape;
				auto* light = a_entry.get();
				auto* source = light ? light->GetSourceLight() : nullptr;
				if (!source || source->GetAppCulled())
					return;
				// FO4: a cone, box or sun has no point falloff the drops could follow.
				const auto shape = light->GetShape();
				if (shape == Shape::kDirectional || shape == Shape::kBox || shape == Shape::kCone)
					return;

				const auto data = LightLimitFix::GetEffectLight(*light, *source);
				const auto has = [&](light_limit_fix::LightFlags a_flag) { return (data.lightFlags & std::to_underlying(a_flag)) != 0; };
				float fade = data.fade;
				float softening = std::max(kMinLightSoftening, data.sizeBias);
				if (!has(light_limit_fix::LightFlags::kInverseSquare)) {
					// FO4: same peak and half distance as the native radius falloff.
					softening = std::max(kMinLightSoftening, kNativeSofteningShare * data.radius * data.radius);
					fade *= softening / light_limit_fix::kScaledUnitsSq;
				}
				const auto toLinear = [linear = has(light_limit_fix::LightFlags::kLinear)](float a_value) {
					return linear ? a_value : std::pow(std::max(a_value, 0.0f), 2.2f);
				};
				const DirectX::XMFLOAT3 color{ toLinear(data.color.x), toLinear(data.color.y), toLinear(data.color.z) };

				const auto& world = source->world.translate;
				const DirectX::XMFLOAT3 offset{ world.x - a_eye.x, world.y - a_eye.y, world.z - a_eye.z };
				const float rank = (color.x + color.y + color.z) * fade / (offset.x * offset.x + offset.y * offset.y + offset.z * offset.z + softening);
				if (rank > 1e-7f)
					candidates.push_back({ source, rank, { world.x, world.y, world.z, softening }, { color.x, color.y, color.z, fade } });
			};
			const std::scoped_lock lock(scene->lightLock);
			for (const auto& light : scene->nonShadowLights)
				consider(light);
			for (const auto& light : scene->shadowLights)
				consider(light);
		}
		_lights.Update(candidates, render::GetRealTimeDelta());
	}

	void RealRain::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		const bool drawing = _stepped && CanDraw();
		_drawing.store(drawing, std::memory_order_release);
		const auto weather = GetWeatherRain();
		const float rainRate = GetRainRate(_settings, weather);
		// Shared data is written twice a frame.
		const auto frame = render::GetFrameState().engineFrame;
		if (!drawing) {
			_lights.Clear();
			_camera = {};
			_motionHistory.Reset();
		} else if (std::exchange(_writeFrame, frame) != frame) {
			if (const auto camera = engine::GetCapturedWorldCameraRecord()) {
				const auto& eye = camera->PosAdjust;
				RecordMotion(!_camera.Update({ eye.x * kUnitsToMeters, eye.y * kUnitsToMeters }, render::GetRealTimeDelta()));
				SelectLights(eye);
			}
		}

		const auto sizes = RainModel::GetSizeClasses(rainRate, weather.storm);
		auto& data = a_feature.realRainSettings;
		data = {
			.Enable = drawing ? 1u : 0u,
			.MotionStretch = _settings.MotionStretch,
			.MotionTransparency = _settings.MotionTransparency,
			.FallPhase = static_cast<float>(_fall * kMetersToUnits),
			.TextureBounds = DirectX::XMFLOAT4{ _footprint.uvBounds.data() },
			.TextureRadiusScale = { _footprint.radiusScale[0], _footprint.radiusScale[1] },
			.RainVisibility = _settings.RainVisibility * _settings.RainVisibilityFactor,
			.ShellVisibility = _settings.ShellVisibility,
			.DropVelocity = _dropVelocity,
			.RainRate = rainRate,
			.ShellDensity = _settings.ShellDensity,
			.Storminess = weather.storm,
			.CurtainChance = kCurtainChance * _settings.CurtainAmount,
			.Gust = { static_cast<float>(_gusts.drift[0]), static_cast<float>(_gusts.drift[1]), static_cast<float>(_gusts.time), _gustiness },
			.Wind = { _wind.direction.x, _wind.direction.y, _wind.speed, _gusts.atCamera },
			.GustPush = { static_cast<float>(_gusts.push[0]) * kMetersToUnits, static_cast<float>(_gusts.push[1]) * kMetersToUnits,
				_gusts.pushVelocity.x * kMetersToUnits, _gusts.pushVelocity.y * kMetersToUnits },
			.WindSwing = { _wind.mean.x, _wind.mean.y, _wind.veer, 0.0f },
			.CameraVelocity = { _camera.velocity.x * kMetersToUnits, _camera.velocity.y * kMetersToUnits, 0.0f, 0.0f },
			.MotionHistory = { _motionHistory.Age(), RainModel::MotionHistory::kRate, static_cast<float>(_motionHistory.Count()), 0.0f },
			// Only thunderstorms have curtains; a weather change fades them.
			.CurtainStrength = _settings.CurtainStrength * weather.storm,
			.ShellOverlap = static_cast<float>(_settings.ShellQuality + 1),
			.RainContrast = _settings.RainContrast,
			.ShellRain = { sizes.slope, sizes.crossSection, 0.0f, 0.0f }
		};
		std::ranges::copy(sizes.classes, data.ShellClasses);
		data.LightCount = _lights.Write(data.LightPosition, data.LightColor);

		const std::scoped_lock lock(_readoutMutex);
		_readout.rainRate = rainRate;
		_readout.storminess = weather.storm;
		_readout.lights = data.LightCount;
		_curtainsVisible = _settings.Curtains && _gustiness > 0.0f && data.CurtainStrength > 0.0f;
	}

	void RealRain::RecordMotion(bool a_teleported)
	{
		// The path before a teleport belongs to another place.
		if (a_teleported)
			_motionHistory.Reset();
		const float real = render::GetRealTimeDelta();
		if (real <= 0.0f)
			return;
		const float game = RE::BSTimer::QGameDeltaTime();
		_motionHistory.Advance({ _dropVelocity.x * real + (_gusts.pushVelocity.x * game - _camera.step.x) * kMetersToUnits,
								   _dropVelocity.y * real + (_gusts.pushVelocity.y * game - _camera.step.y) * kMetersToUnits },
			real);
	}

	void RealRain::DrawLayers(ID3D11DeviceContext* a_context, const RE::BSParticleShaderCubeEmitter& a_emitter)
	{
		const auto* water = RE::TESWaterSystem::GetSingleton();
		if ((!_settings.Layers && !_curtainsVisible) || !IsDrawing() || (water && water->underwater))
			return;
		_layers.Draw(a_context, { .emitter = a_emitter,
									.history = _motionHistory,
									.dropMotion = { _dropVelocity.x + (_gusts.pushVelocity.x - _camera.velocity.x) * kMetersToUnits,
										_dropVelocity.y + (_gusts.pushVelocity.y - _camera.velocity.y) * kMetersToUnits },
									.zenithDepth = Skylighting::GetSingleton()->GetZenithDepthSRV(),
									.shells = _settings.Layers,
									.curtains = _curtainsVisible });
	}

	void RealRain::Prepass()
	{
		rain_pass::BeginFrame();
		_layers.ReleaseIdle();
	}

	void RealRain::BindRain(ID3D11DeviceContext* a_context) noexcept
	{
		constexpr auto kTarget = engine::ShaderInjectionTarget::kEffect;
		if (!engine::ActiveShaderInjectionVariantHasDefine(kTarget, "ENVCUBE_RAIN") ||
			!engine::ActiveShaderInjectionVariantHasDefine(kTarget, "REAL_RAIN"))
			return;
		_boundFrame.store(render::GetFrameState().engineFrame, std::memory_order_release);
		_binds.fetch_add(1, std::memory_order_acq_rel);
		if (!IsDrawing())
			return;
		ID3D11ShaderResourceView* resources[]{ _raindrops.get(), engine::GetSkyReflectionCubeSRV() };
		engine::BindInjectionShaderResources(a_context, render::kRaindropSlot.first, static_cast<UINT>(std::size(resources)), resources);
		// Drops cover what is behind them, where the game's rain only adds light.
		if (engine::CaptureShaderInjectionBlendState(a_context)) {
			constexpr std::array<float, 4> factor{};
			a_context->OMSetBlendState(_alphaBlend.get(), factor.data(), 0xFFFFFFFFu);
		}
	}

	void RealRain::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		const auto readout = [this] {
			const std::scoped_lock lock(_readoutMutex);
			return _readout;
		}();
		a_sink.Field("operational", IsInjectionOperational())
			.Field("drawing", IsDrawing())
			.Field("rain_binds", _binds.load(std::memory_order_relaxed))
			.Field("density_in", static_cast<double>(readout.densityIn))
			.Field("density_out", static_cast<double>(readout.densityOut))
			.Field("copies", static_cast<double>(readout.copies))
			.Field("rain_rate", static_cast<double>(readout.rainRate))
			.Field("storminess", static_cast<double>(readout.storminess))
			.Field("wind_speed", static_cast<double>(readout.windSpeed))
			.Field("wind_angle", static_cast<double>(readout.windAngle))
			.Field("engine_drift", static_cast<double>(readout.engineDrift))
			.Field("added_drift", static_cast<double>(readout.addedDrift))
			.Field("gustiness", static_cast<double>(readout.gustiness))
			.Field("gust_at_camera", static_cast<double>(readout.gustAtCamera))
			.Field("lights", readout.lights);
		_layers.CollectTelemetry(a_sink);
	}

	void RealRain::DrawSettings()
	{
		constexpr auto kLogarithmic = dmui::ui::SliderFlags::kLogarithmic;
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "real-rain-rain", "Rain" }; section) {
			field(&Settings::RainRate, { .format = "%.1f mm/h", .flags = kLogarithmic });
			field(&Settings::WindSensitivity, { .format = "x%.2f", .flags = kLogarithmic });
		}
		if (const ui::Section section{ "real-rain-drops", "Drops" }; section) {
			field(&Settings::MotionStretch, { .format = "%.2f" });
			field(&Settings::MotionTransparency, { .format = "%.2f" });
			field(&Settings::RainVisibility, { .format = "%.1f", .flags = kLogarithmic });
			field(&Settings::RainVisibilityFactor, { .format = "x%.2f", .flags = kLogarithmic });
			field(&Settings::RainContrast, { .format = "%.2f" });
			field(&Settings::DropDensity);
		}
		if (const ui::Section section{ "real-rain-gusts", "Wind Gusts" }; section) {
			field(&Settings::Gusts);
			const dmui::DisabledScope disabled{ !field.Values().Gusts };
			field(&Settings::WindGusts, { .format = "%.2f" });
			field(&Settings::Curtains);
			const dmui::DisabledScope noCurtains{ !field.Values().Curtains };
			field(&Settings::CurtainAmount, { .format = "%.2f" });
			field(&Settings::CurtainStrength, { .format = "%.1f", .flags = kLogarithmic });
		}
		if (const ui::Section section{ "real-rain-shells", "Rain Shells" }; section) {
			field(&Settings::Layers);
			const dmui::DisabledScope disabled{ !field.Values().Layers };
			field(&Settings::ShellVisibility, { .format = "%.1f", .flags = kLogarithmic });
			field(&Settings::ShellDensity, { .format = "%.2f" });
			static const std::array qualities{
				dmui::ChoiceOption<std::int32_t>{ 0, "Low", "low" },
				dmui::ChoiceOption<std::int32_t>{ 1, "Medium", "medium" },
				dmui::ChoiceOption<std::int32_t>{ 2, "High", "high" }
			};
			field.Choice(&Settings::ShellQuality, qualities);
		}
	}

	namespace
	{
		cs::AutoRegister<RealRain> _autoRegister;
	}
}
