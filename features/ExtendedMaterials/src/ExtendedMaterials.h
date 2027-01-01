#pragma once

#include "ExtendedMaterialsSettings.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "HeightPyramidCache.h"
#include "ShaderDefines.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace cs::features
{
	class ExtendedMaterials : public ShaderFeature<extended_materials_shader::kShaderDefines>
	{
	public:
		static ExtendedMaterials* GetSingleton();

		std::string_view GetName() const override { return "ExtendedMaterials"; }
		LightingSwitch LightingInput() const noexcept override { return &render::PresetLighting::extendedMaterials; }
		std::string_view GetDisplayName() const override { return "Extended Materials"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override { return "Gives flat textures on objects and terrain real depth."; }

		void Load() override;
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) override;
		void DrawSettings() override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&) override;

		// Render thread: binds the pyramid of a height map the current draw marches.
		void BindHeightPyramid(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_height, std::uint32_t a_channel);

		using Settings = extended_materials::Settings;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		ExtendedMaterials() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		[[nodiscard]] bool ShadowsActive() const noexcept;
		void BindPrepassHeightPyramid(ID3D11DeviceContext* a_context);

		settings::LiveSettings<extended_materials::kSchema> _live;
		const Settings& _settings = _live.Get();
		extended_materials::HeightPyramidCache _heightPyramids;
	};
}
