#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "ShaderDefines.h"
#include "Utils/CSUtil.h"
#include "WetnessEffectsSettings.h"

#include <array>
#include <atomic>
#include <optional>
#include <string>

namespace cs::features
{
	class WetnessEffects : public ShaderFeature<wetness_effects::kShaderDefines>
	{
	public:
		static WetnessEffects* GetSingleton();

		std::string_view GetName() const override { return "WetnessEffects"; }
		std::string_view GetDisplayName() const override { return "Wetness Effects"; }
		std::string GetCategory() const override { return FeatureCategories::kWater; }
		std::string GetFeatureSummary() const override
		{
			return "Rain wets surfaces per pixel: sheltered spots stay dry, flat ground gathers puddles with ripples and splashes, walls carry running water and shores stay wet.";
		}

		void Load() override;
		void Prepass() override;
		void DrawSettings() override;
		std::span<FeatureDebugOverride> GetDebugOverrides() noexcept override { return _overrides; }
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;

		using Settings = wetness_effects::Settings;

		// Without our rain rings the game's ripple meshes stay.
		bool ShowsVanillaRipples() const noexcept
		{
			return _settings.EnableVanillaRipples || !_settings.EnableWetnessEffects || !IsEnabled() || !IsInjectionOperational();
		}

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		WetnessEffects() = default;

		// FO4: native g rises and falls on its own; puddles follow it without a jump.
		class PuddleCurve
		{
		public:
			float Update(float a_wetness) noexcept;

		private:
			float _previous = 0.0f;
			float _puddle = 0.0f;
			float _peakWetness = 0.0f;
			float _peakPuddle = 0.0f;
			bool _drying = false;
		};

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		settings::LiveSettings<wetness_effects::kSchema> _live;
		const Settings& _settings = _live.Get();

		// Render thread; telemetry reads the atomics.
		double _time = 0.0;
		PuddleCurve _puddleCurve;
		// Overrides of the game's own values, from Prepass until the world is drawn.
		std::optional<util::ScopedValue<float>> _nativeWetness, _nativeRain;
		std::atomic<float> _wetness{ 0.0f };
		std::atomic<float> _raining{ 0.0f };
		std::atomic<float> _puddleWetness{ 0.0f };

		std::array<FeatureDebugOverride, 3> _overrides{ {
			{ "wetness", "Wetness", 2.0f },
			{ "puddleWetness", "Puddle Wetness", 2.0f },
			{ "rain", "Rain", 1.0f },
		} };
	};
}
