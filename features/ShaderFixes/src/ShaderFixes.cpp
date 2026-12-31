#include "ShaderFixes.h"

#include "../../../package/Shaders/FO4/ShaderFixesFlags.h"
#include "DistantLandBorders.h"
#include "LandscapeSeams.h"
#include "MotionVectors.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/SharedDataLayout.h"

#include "RE/B/BSTextureDB.h"
#include "RE/P/Precipitation.h"
#include "RE/S/ShadowSceneNode.h"
#include "RE/S/Sky.h"
#include "RE/T/TES.h"
#include "RE/T/TESWorldSpace.h"

namespace cs::features
{
	namespace
	{
		struct SetWetnessEnvMap_Hook
		{
			// Re-setting the same worldspace passes no name, leaving the eye cube.
			static void thunk(RE::Sky* a_this, const RE::BSFixedString& a_name)
			{
				const auto* tes = RE::TES::GetSingleton();
				const auto* world = tes ? tes->worldSpace : nullptr;
				func(a_this, world ? world->waterEnvMap.textureName : a_name);

				// The engine waits forever on a cube that was already loaded and released.
				auto* scene = engine::GetWorldShadowSceneNode();
				if (!scene || !a_this->precip)
					return;
				RE::NiPointer<RE::NiTexture> cube;
				RE::BSTextureDB::GetTextureFromHandle(cube, a_this->precip->wetnessEnvMapTexture);
				if (cube)
					scene->wetnessEnvMap = cube;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	ShaderFixes* ShaderFixes::GetSingleton()
	{
		static ShaderFixes instance;
		return &instance;
	}

	void ShaderFixes::Load()
	{
		if (!engine::RegisterFeatureShaderBindings(*this) || !engine::RegisterFeatureShaderBindings(shader_fixes::kMotionVectorContribution, _motionVectorDefines)) {
			FailLoad("Shader Fixes shader contribution registration failed.");
			return;
		}
		if (auto installed = shader_fixes::InstallMotionVectors(*this); !installed) {
			FailLoad(std::move(installed.error()));
			return;
		}
		stl::detour_thunk<SetWetnessEnvMap_Hook>(RE::ID::Sky::SetWetnessEnvMap);
		shader_fixes::InstallLandscapeSeams();
		shader_fixes::InstallDistantLandBorders();
	}

	bool ShaderFixes::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return engine::ValidateShaderInjectionRoutes(shader_fixes::kMotionVectorContribution, a_error);
	}

	void ShaderFixes::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		// Operational means every MRT3 writer and reader target runs injected.
		if (IsInjectionOperational())
			a_fo4.ShaderFixesFlags = ShaderFixesFlags::EncodedHairDirection;
	}

	void ShaderFixes::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		shader_fixes::CollectMotionVectorTelemetry(a_sink);
	}

	namespace
	{
		cs::AutoRegister<ShaderFixes> _autoRegister;
	}
}
