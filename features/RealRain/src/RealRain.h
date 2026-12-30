#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Features/RealRain/RainModel.h"
#include "Features/RealRain/TextureFootprint.h"
#include "RainLayers.h"
#include "RealRainSettings.h"
#include "ShaderDefines.h"

#include <DirectXMath.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace RE
{
	class BSGeometry;
	class BSParticleShaderCubeEmitter;
}

namespace cs::features
{
	class RealRain : public ShaderFeature<real_rain_shader::kShaderDefines>
	{
	public:
		using Settings = real_rain::Settings;

		static RealRain* GetSingleton();

		std::string_view GetName() const override { return "RealRain"; }
		std::string_view GetDisplayName() const override { return "Real Rain"; }
		std::string GetCategory() const override { return FeatureCategories::kWater; }
		std::string GetFeatureSummary() const override
		{
			return "Rain as real rain looks: refractive drops, sized and falling as real rain, that catch the sun and nearby lamps, and wind gusts that sweep sheets of rain past.";
		}

		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void Prepass() override;
		void DrawSettings() override;
		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&) override;

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;

		// Advances the rain one engine step and returns the density to draw.
		float Step(const RE::BSGeometry* a_geometry, const RE::BSParticleShaderCubeEmitter& a_emitter,
			float a_seconds, float a_boxSize, float a_density);

	private:
		struct Readout
		{
			float densityIn = 0.0f, densityOut = 0.0f;
			float copies = 0.0f;
			float rainRate = 0.0f, storminess = 0.0f;
			float windSpeed = 0.0f, windAngle = 0.0f;
			float engineDrift = 0.0f, addedDrift = 0.0f;
			float gustiness = 0.0f, gustAtCamera = 1.0f;
			std::uint32_t lights = 0;
		};

		RealRain() = default;

		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Our rain shaders drew within the last frames and may take over.
		bool CanDraw() const noexcept;
		// Shared data stops updating when the feature is switched off.
		bool IsDrawing() const noexcept { return _drawing.load(std::memory_order_acquire) && CanDraw(); }
		void BindRain(ID3D11DeviceContext* a_context) noexcept;
		void AdvanceMotion(const RE::BSParticleShaderCubeEmitter& a_emitter, float a_seconds, float a_boxSize);
		void SelectLights(const DirectX::XMFLOAT4& a_eye);
		void RecordMotion(bool a_teleported);
		void DrawLayers(ID3D11DeviceContext* a_context, const RE::BSParticleShaderCubeEmitter& a_emitter);

		settings::LiveSettings<real_rain::kSchema> _live;
		const Settings& _settings = _live.Get();

		winrt::com_ptr<ID3D11ShaderResourceView> _raindrops;
		winrt::com_ptr<ID3D11BlendState> _alphaBlend;
		RealRainTexture::Footprint _footprint;

		// Engine step.
		bool _stepped = false;
		std::uint32_t _stepFrame = 0;
		RainModel::Wind _wind;
		float _gustiness = 0.0f;
		RainModel::Gusts _gusts;
		double _fall = 0.0;  // meters
		DirectX::XMFLOAT4 _dropVelocity{};

		// Shared data.
		std::uint32_t _writeFrame = 0;
		RainModel::CameraMotion _camera;
		RainModel::MotionHistory _motionHistory;
		RainModel::LightList _lights;

		RainLayers _layers;
		bool _curtainsVisible = false;

		std::atomic_bool _drawing{ false };
		std::atomic_uint32_t _boundFrame{ 0 };
		std::atomic_uint64_t _binds{ 0 };

		mutable std::mutex _readoutMutex;
		Readout _readout;
	};
}
