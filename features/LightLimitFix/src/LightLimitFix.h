#pragma once

#include "Contact/ContactLights.h"
#include "Feature.h"
#include "LightLimitFixSettings.h"
#include "ShaderDefines.h"

#include <atomic>
#include <optional>
#include <span>

namespace cs::features
{
	class LightLimitFix : public ShaderFeature<light_limit_fix::kShaderDefines>
	{
	public:
		static LightLimitFix* GetSingleton();
		std::string_view GetName() const override { return "LightLimitFix"; }
		std::string_view GetDisplayName() const override { return "Light Limit Fix"; }
		bool SupportsEnableToggle() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kLighting; }
		std::string GetFeatureSummary() const override
		{
			return "Every nearby light reaches effects and water. Placed lights can fade like real ones.";
		}
		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void OnDataLoaded() override;
		void OnPostPostLoad() override;
		void OnRuntimeQuarantined(std::string_view, std::string_view) noexcept override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void Prepass() override;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		void DrawSettings() override;
		std::string_view GetEditorTitle() const override { return "Lights"; }
		void DrawEditor(const std::optional<host::WorldView>& a_view, ui::EditSession& a_edits) override;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		// Applies at the next launch: the boot value gates light creation.
		bool DeriveUnauthoredLights() const noexcept { return _settings.deriveUnauthoredLights; }
		light_limit_fix::LocalShadowConfig GetLocalShadowConfig() const noexcept;
		// Render thread, after Prepass; null in frames without a light gather.
		std::optional<std::span<const light_limit_fix::ContactLight>> GetContactLights() const noexcept;
		// Native data while the feature is off.
		static light_limit_fix::LightData GetEffectLight(RE::BSLight& a_light, const RE::NiLight& a_source);
		void DrawFailLoadMessage() override { DrawSettings(); }
		std::string GetStartupNotice() const override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

	private:
		bool PrepareInjectionVariants(std::string& a_error) override;
		LightLimitFix() { PublishSettings(); }
		void PublishSettings() noexcept;

		settings::LiveSettings<light_limit_fix::kSchema> _live{ { .finalize = [this](const light_limit_fix::Settings&) { PublishSettings(); } } };
		const light_limit_fix::Settings& _settings = _live.Get();
		std::atomic_bool _enableLocalShadows;
		std::atomic<std::uint32_t> _localShadowSlots, _localShadowResolution, _localShadowSamples;
		std::atomic<float> _localShadowFilterScale;
	};
}
