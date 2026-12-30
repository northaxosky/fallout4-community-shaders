#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "GrassLightingSettings.h"
#include "ShaderDefines.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace RE
{
	class BSTriShape;
	namespace BSGraphics
	{
		class VertexBuffer;
	}
}

namespace cs::features
{
	class GrassLighting : public ShaderFeature<grass_lighting_shader::kShaderDefines>
	{
	public:
		static GrassLighting* GetSingleton();

		std::string_view GetName() const override { return "GrassLighting"; }
		std::string_view GetDisplayName() const override { return "Grass Lighting"; }
		std::string GetCategory() const override { return FeatureCategories::kLandscapeAndTextures; }
		std::string GetFeatureSummary() const override
		{
			return "Darkens grass toward its roots and rounds the light on each clump.";
		}

		void Load() override;
		void Prepass() override;
		void DrawSettings() override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;

		using Settings = grass_lighting::Settings;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		GrassLighting() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Negative for flat ground cover, zero without a mesh.
		[[nodiscard]] float GetCanopyHeight(RE::BSTriShape& a_shape);

		settings::LiveSettings<grass_lighting::kSchema> _live;
		const Settings& _settings = _live.Get();

		// Render thread only. Cleared each frame, so no key outlives its mesh.
		std::unordered_map<const RE::BSGraphics::VertexBuffer*, float> _heights;
		std::uint32_t _framesWithoutGrass = 0;
		std::atomic<std::uint32_t> _meshes{ 0 };
		// Meshes whose height came from their bounds.
		std::atomic<std::uint32_t> _unread{ 0 };
	};
}
