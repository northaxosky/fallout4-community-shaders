#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/SharedFeatureData.h"
#include "ShaderDefines.h"
#include "SkinSettings.h"

#include <string>

#include <winrt/base.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11SamplerState;
struct ID3D11ShaderResourceView;
struct IDXGIAdapter;

namespace cs::features
{
	class Skin : public ShaderFeature<skin_shader::kShaderDefines>
	{
	public:
		static Skin* GetSingleton();

		std::string_view GetName() const override { return "Skin"; }
		std::string_view GetDisplayName() const override { return "Advanced Skin"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override
		{
			return "Physically based skin with a broad and a tight highlight, soft fuzz at the edges and pore detail.";
		}

		void Load() override;
		void OnDataLoaded() override;
		void DrawSettings() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;
		// The shader-side settings; path tracing hands them to its own skin materials.
		[[nodiscard]] render::SkinData GetSharedSettings() const noexcept;

		using Settings = skin::Settings;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		Skin() = default;

		void BindDetailNormal(ID3D11DeviceContext* a_context) const;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		settings::LiveSettings<skin::kSchema> _live;
		const Settings& _settings = _live.Get();

		winrt::com_ptr<ID3D11ShaderResourceView> _detailNormal;
		winrt::com_ptr<ID3D11SamplerState> _detailSampler;
	};
}
