#include "GrassWind.h"

#include "Render/FrameBindings.h"
#include "Render/SubstrateSlots.h"
#include "Wind.h"

#include "RE/B/BSShaderManager.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cs::features::wind
{
	void GrassWind::CreateResources()
	{
		_buffer = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<GrassWindCB>());
		_buffer->SetName("Wind::GrassWind");
	}

	void GrassWind::Update(const Settings& a_settings, double a_seconds, const DirectX::XMFLOAT2& a_eye)
	{
		const auto& wind = ::Wind::Get();
		const float storm = std::clamp(wind.storminess, 0.0f, 1.0f);
		// A step over a second is a pause or a load.
		const double step = std::clamp(a_seconds - _seconds, 0.0, 1.0);
		_seconds = a_seconds;
		_swayScale = 1.0f + a_settings.WindStormBoost * storm;

		_constants.Gust = a_settings.WindGustStrength;
		// Calm gusts peak lower; dividing by the peak shakes grass as much.
		_constants.Flutter = a_settings.WindFlutterStrength * (1.0f + 0.25f * std::clamp(wind.rain, 0.0f, 1.0f)) / ::Wind::GetGustPeak(storm);
		_constants.RippleScale = std::lerp(1.0f, a_settings.WindStormRipple, storm);
		_constants.StormWave = a_settings.WindStormWaveSpeed > 0.0f || a_settings.WindStormWaveVariation > 0.0f ? storm : 0.0f;
		_constants.StormVariation = a_settings.WindStormWaveVariation;

		// The front follows the weather's wind, so storm turns never re-time it.
		const auto direction = wind.baseDirection;
		const float secondsPerUnit = a_settings.WindGustFront ? 1.0f / a_settings.WindFrontSpeed : 0.0f;
		_constants.FrontParams[0] = direction.x;
		_constants.FrontParams[1] = direction.y;
		_constants.FrontParams[2] = secondsPerUnit;
		// The shader measures from the camera; its travel fixes the front to land.
		_frontDelay += (static_cast<double>(direction.x) * (a_eye.x - _eye.x) + static_cast<double>(direction.y) * (a_eye.y - _eye.y)) * secondsPerUnit;
		_eye = a_eye;
		const double cameraDelay = a_settings.WindGustFront ? _frontDelay : 0.0;
		::Wind::SetCameraGustDelay(static_cast<float>(cameraDelay));
		for (std::uint32_t i = 0; i < kGustTableSize; ++i) {
			const double offset = kGustTableHalfWindow * (2.0 * i / (kGustTableSize - 1) - 1.0);
			_constants.GustTable[i] = ::Wind::GetGustAtOffset(static_cast<float>(offset - cameraDelay));
		}
		_constants.GustPrevSeconds = static_cast<float>(step);

		// Whole turns drop out so the phase stays small as a float.
		constexpr double kTurn = 2.0 * std::numbers::pi;
		const double rate = a_settings.WindFlutterSpeed * kTurn;
		const double phase = std::fmod(a_seconds * rate, kTurn * 4096.0);
		_constants.FlutterPhase = static_cast<float>(phase);
		_constants.FlutterPrevPhase = static_cast<float>(phase - rate * step);

		// FO4: each grass has its own wave period, so storms scale the clock.
		using TimerMode = RE::BSShaderManager::BSShaderTimerMode;
		const double clock = RE::BSShaderManager::State::GetSingleton()->GetTimerValue(TimerMode::kAccumulatedDelta);
		_stormExtra += std::clamp(clock - _clock, 0.0, 1.0) * a_settings.WindStormWaveSpeed * storm;
		_clock = clock;
		_stormTimePrevious = _stormTime;
		_stormTime = clock > 0.0 ? static_cast<float>((clock + _stormExtra) / clock) : 1.0f;
	}

	void GrassWind::WriteSharedData(render::FO4SharedDataCB& a_fo4) const
	{
		a_fo4.EnabledGrassWind = 1u;
		a_fo4.GrassSwayScale = _swayScale;
		a_fo4.GrassStormTime = _stormTime;
		a_fo4.GrassStormTimePrevious = _stormTimePrevious;
	}

	void GrassWind::Bind(ID3D11DeviceContext* a_context) const
	{
		_buffer->Update(_constants);
		ID3D11Buffer* const buffer = _buffer->CB();
		engine::BindFrameConstantBuffers(a_context, engine::ShaderStage::kVertex, render::kGrassWindSlot, 1, &buffer);
	}
}
