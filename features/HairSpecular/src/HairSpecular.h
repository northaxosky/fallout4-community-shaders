#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "HairSpecularSettings.h"
#include "Render/SharedFeatureData.h"
#include "ShaderDefines.h"

#include <string>

#include <winrt/base.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;
struct IDXGIAdapter;

namespace cs::features
{
	class HairSpecular : public ShaderFeature<hair_specular_shader::kShaderDefines>
	{
	public:
		static HairSpecular* GetSingleton();

		std::string_view GetName() const override { return "HairSpecular"; }
		std::string_view GetDisplayName() const override { return "Hair Specular"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override
		{
			return "Provides better hair shading with realistic specular highlights and tangent-based light interaction for more lifelike hair appearance.";
		}

		void Load() override;
		void DrawSettings() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;
		// The shader-side settings; path tracing hands them to its own hair materials.
		[[nodiscard]] render::HairSpecularSettings GetSharedSettings() const noexcept;

		using Settings = hair_specular::Settings;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		HairSpecular() = default;

		void BindTangentShift(ID3D11DeviceContext* a_context) const;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		settings::LiveSettings<hair_specular::kSchema> _live;
		const Settings& _settings = _live.Get();

		winrt::com_ptr<ID3D11ShaderResourceView> _tangentShift;
	};
}
