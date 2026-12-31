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
		// Fixes compile into the injected variants; loading is the only switch.
		bool SupportsEnableToggle() const override { return false; }
		bool DefaultLoaded() const override { return true; }
		std::string GetCategory() const override { return FeatureCategories::kDisplay; }
		std::string GetFeatureSummary() const override { return "Fixes for the game's own shader bugs."; }

		void Load() override;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;
	};
}
