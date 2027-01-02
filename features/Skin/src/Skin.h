#pragma once

#include "ActorWetness.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/SharedFeatureData.h"
#include "ShaderDefines.h"
#include "SkinEditor.h"
#include "SkinLibrary.h"
#include "SkinSettings.h"
#include "SkinSurfaces.h"

#include <string>

#include <winrt/base.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11SamplerState;
struct ID3D11ShaderResourceView;
struct IDXGIAdapter;

namespace cs::engine
{
	class PrepassDrawContext;
	struct PrepassRecord;
}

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
			return "Realistic skin with natural shine, pores, soft edges, sweat and water.";
		}

		void Load() override;
		void OnDataLoaded() override;
		void GameReset() override;
		void Prepass() override;
		void DrawSettings() override;
		std::string_view GetEditorTitle() const override { return "Skin"; }
		void DrawEditor(const std::optional<host::WorldView>& a_view, ui::EditSession& a_edits) override { _editor.Draw(a_view, a_edits); }
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;
		// The shader-side settings; path tracing hands them to its own skin materials.
		[[nodiscard]] render::SkinData GetSharedSettings() const noexcept;

		using Settings = skin::Settings;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		Skin();

		static std::uint16_t ActorSlot(engine::PrepassDrawContext& a_draw) noexcept;
		static engine::PrepassRecord ClassifyRecord(engine::PrepassDrawContext& a_draw) noexcept;
		// Without a material file, the shared targets hold nothing to shade.
		[[nodiscard]] bool HasMaterials() const noexcept;
		void UpdateCharacters();
		void UploadMaterials(ID3D11DeviceContext* a_context);
		void BindPrepass(ID3D11DeviceContext* a_context);

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		settings::LiveSettings<skin::kSchema> _live;
		const Settings& _settings = _live.Get();

		skin::ActorWetness _actorWetness;
		skin::SkinLibrary _library;
		skin::SkinSurfaces _surfaces;
		skin::SkinEditor _editor{ _library, _surfaces, _settings };
		// The common settings in the uploaded rows.
		render::SkinData _uploadedCommon{};
		winrt::com_ptr<ID3D11ShaderResourceView> _detailNormal;
		winrt::com_ptr<ID3D11SamplerState> _detailSampler;
	};
}
