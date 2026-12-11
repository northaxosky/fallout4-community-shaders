#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "HairSpecularSettings.h"
#include "ShaderDefines.h"

#include <string>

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
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;

		using Settings = hair_specular::Settings;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		HairSpecular() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		settings::LiveSettings<hair_specular::kSchema> _live;
		const Settings& _settings = _live.Get();
	};
}
