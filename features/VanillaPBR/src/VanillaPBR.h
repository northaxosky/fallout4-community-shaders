#pragma once

#include "BlurMatch.h"
#include "Feature.h"
#include "Render/DerivedBlendStates.h"
#include "ShaderDefines.h"
#include "VanillaPBRSettings.h"

namespace cs::features
{
	class VanillaPBR : public ShaderFeature<vanilla_pbr::kShaderDefines>
	{
	public:
		static VanillaPBR* GetSingleton();
		std::string_view GetName() const override { return "VanillaPBR"; }
		std::string_view GetDisplayName() const override { return "Vanilla PBR"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override { return "Realistic shine and reflections for the game's own materials."; }
		void Load() override;
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) override;
		void Prepass() override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB&) override;
		void DrawSettings() override;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		FullscreenDebugData GetFullscreenDebugData() const noexcept override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink&) const override;

	private:
		bool ValidateInjectionPrerequisites(std::string&) override;
		void BindMaterialInputs(ID3D11DeviceContext* a_context) const;
		void BindGlassBlend(ID3D11DeviceContext* a_context);
		settings::LiveSettings<vanilla_pbr::kSchema> _live;
		const vanilla_pbr::Settings& _settings = _live.Get();
		std::atomic_bool _directEnabled{ false }, _liveEnvironmentEnabled{ false }, _liveEnvironmentReady{ false };
		vanilla_pbr::BlurMatch _blurMatch;
		render::DerivedBlendStateCache _glassBlend{ "VanillaPBR/GlassBlend" };
		std::atomic_uint64_t _glassDraws{ 0 };
		std::atomic_bool _blurMatchCreated{ false };
		// Set off the render thread; Prepass releases the adopted cubes.
		std::atomic_bool _releaseBlurMatch{ false };
		// Render thread: composite draws capture the authored cubes while enabled.
		bool _blurMatchActive = false;
		// Render thread: this frame's table, or null before it is ready.
		ID3D11ShaderResourceView* _table = nullptr;
	};
}
