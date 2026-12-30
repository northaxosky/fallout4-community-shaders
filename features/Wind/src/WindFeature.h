#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "GrassWind.h"
#include "ShaderDefines.h"
#include "Wind.h"
#include "WindSettings.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace RE
{
	class Sky;
}

namespace cs::features
{
	// Runs the shared Wind service and steers the engine's foliage wind with it.
	class WindFeature : public ShaderFeature<wind_shader::kShaderDefines>
	{
	public:
		using Settings = wind::Settings;

		static WindFeature* GetSingleton();

		std::string_view GetName() const override { return "Wind"; }
		std::string GetCategory() const override { return FeatureCategories::kLandscapeAndTextures; }
		std::string GetFeatureSummary() const override
		{
			return "Shared wind for grass, nearby trees and cables, with gusts that sweep across the grass, storm turns and lulls.";
		}
		// Trees and cables keep the shared wind while custom shaders are off.
		bool FollowsShaderOwnership() const override { return false; }

		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;
		void Prepass() override;
		void DrawSettings() override;

		// Game thread, after Sky::UpdateWind.
		void OnWindUpdated(const RE::Sky& a_sky);

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;

	private:
		WindFeature() = default;
		bool ValidateInjectionPrerequisites(std::string& a_error) override;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		void ApplySettings() const;

		struct Status
		{
			::Wind::Ambient wind{};
			float cameraGust = 0.0f;
		};
		Status GetStatus() const;

		settings::LiveSettings<wind::kSchema> _live;
		const Settings& _settings = _live.Get();

		// Guards the wind service, which the render thread and the menu also read.
		mutable std::mutex _mutex;
		double _seconds = 0.0;
		wind::GrassWind _grass;
		std::uint32_t _grassFrame = UINT32_MAX;
		std::atomic_bool _resourcesReady{ false };

		// Game thread only.
		std::uint32_t _frame = 0;
	};
}
