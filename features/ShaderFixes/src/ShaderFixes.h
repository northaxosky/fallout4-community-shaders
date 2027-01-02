#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "ShaderDefines.h"

namespace cs::features
{
	class ShaderFixes : public ShaderFeature<shader_fixes::kShaderDefines>
	{
	public:
		static ShaderFixes* GetSingleton();

		std::string_view GetName() const override { return "ShaderFixes"; }
		std::string_view GetDisplayName() const override { return "Shader Fixes"; }
		bool SupportsEnableToggle() const override { return false; }
		bool AlwaysLoaded() const override { return true; }
		bool IsInMenu() const override { return false; }
		// The CPU corrections keep running while shader ownership is off.
		bool FollowsShaderOwnership() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kDisplay; }

		void Load() override;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;

	protected:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;

	private:
		engine::OwnedShaderDefineProvider _motionVectorDefines{ shader_fixes::kMotionVectorShaderDefines, *this };
	};
}
