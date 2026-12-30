#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Wind.h"
#include "WindSettings.h"

#include <cstdint>
#include <mutex>

namespace RE
{
	class Sky;
}

namespace cs::features
{
	// Runs the shared Wind service and steers the engine's foliage wind with it.
	class WindFeature : public Feature
	{
	public:
		using Settings = wind::Settings;

		static WindFeature* GetSingleton();

		std::string_view GetName() const override { return "Wind"; }
		std::string GetCategory() const override { return FeatureCategories::kLandscapeAndTextures; }
		std::string GetFeatureSummary() const override
		{
			return "Shared wind for grass, nearby trees and cables, with gusts, storm turns and lulls.";
		}

		void Load() override;
		void DrawSettings() override;

		// Game thread, after Sky::UpdateWind.
		void OnWindUpdated(const RE::Sky& a_sky);

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;

	private:
		WindFeature() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		void ApplySettings() const;
		::Wind::Ambient GetStatus() const;

		settings::LiveSettings<wind::kSchema> _live;
		const Settings& _settings = _live.Get();

		// Game thread only.
		double _seconds = 0.0;
		std::uint32_t _frame = 0;

		mutable std::mutex _statusMutex;
		::Wind::Ambient _status{};
	};
}
