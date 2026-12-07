#include "LODBlending.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>

#include <string>
#include <type_traits>
#include <utility>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/ObjectLOD.h"
#include "Render/ShaderSubclassHooks.h"
#include "Render/SharedData.h"
#include "Telemetry/Telemetry.h"

namespace cs::features
{
	namespace
	{
		bool ClassifyObjectLOD(cs::engine::PrepassDrawContext& a_draw) noexcept
		{
			return a_draw.InObjectLOD();
		}
	}

	LODBlending* LODBlending::GetSingleton()
	{
		static LODBlending instance;
		return &instance;
	}

	void LODBlending::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("LOD Blending shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassLaneComponent::kX, &ClassifyObjectLOD)) {
			FailLoad("LOD Blending prepass draw classifier installation failed.");
			return;
		}
	}

	void LODBlending::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed));
		cs::engine::WritePrepassLaneTelemetry(a_sink, cs::engine::PrepassLaneComponent::kX, "lod");
	}

	bool LODBlending::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no LOD blending settings");
	}

	void LODBlending::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4)
	{
		if (!_injectionsOperational.load(std::memory_order_acquire))
			return;
		a_fo4.EnabledLODBlending = 1u;
		a_feature.lodBlendingSettings = {
			.LODTerrainBrightness = _settings.LODTerrainBrightness,
			.LODObjectBrightness = _settings.LODObjectBrightness,
			.DisableTerrainVertexColors = _settings.DisableTerrainVertexColors ? 1u : 0u,
			.LODTerrainGamma = _settings.LODTerrainGamma,
			.LODObjectGamma = _settings.LODObjectGamma
		};
	}

	void LODBlending::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "lod-brightness", "Brightness" }; section) {
			field(&Settings::LODTerrainBrightness, { .format = "%.2f" });
			field(&Settings::LODObjectBrightness, { .format = "%.2f" });
		}
		if (const ui::Section section{ "lod-gamma", "Gamma" }; section) {
			field(&Settings::LODTerrainGamma, { .format = "%.2f" });
			field(&Settings::LODObjectGamma, { .format = "%.2f" });
		}
		if (const ui::Section section{ "lod-terrain", "Terrain" }; section)
			field(&Settings::DisableTerrainVertexColors);
	}

	namespace
	{
		cs::AutoRegister<LODBlending> _autoRegister;
	}
}
