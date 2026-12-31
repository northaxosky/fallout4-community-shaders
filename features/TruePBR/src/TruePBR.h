#pragma once

#include "DecalHooks.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "MaterialEditor.h"
#include "RecordTable.h"
#include "Render/FullscreenPass.h"
#include "ShaderDefines.h"
#include "TruePBRSettings.h"
#include "Utils/CSBuffer.h"

namespace cs::features
{
	class TruePBR : public ShaderFeature<true_pbr::kShaderDefines>
	{
	public:
		static TruePBR* GetSingleton();
		std::string_view GetName() const override { return "TruePBR"; }
		std::string_view GetDisplayName() const override { return "True PBR"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override { return "Supports PBR materials, with real metal and roughness textures."; }
		void Load() override;
		void OnDataLoaded() override;
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) override;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB&) override;
		void DrawSettings() override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink&) const override;
		bool HasDebugUI() const override { return true; }
		void DrawDebug() override;
		void Prepass() override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		FullscreenDebugData GetFullscreenDebugData() const noexcept override;

		using Settings = true_pbr::Settings;

	private:
		TruePBR() = default;
		bool ValidateInjectionPrerequisites(std::string&) override;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		void BindRecordTable(ID3D11DeviceContext*);
		void BindDecalGroup(ID3D11DeviceContext*);
		bool RegisterMaterialTargets();
		bool RegisterForwardDefines();
		void BuildEmissiveClamp(ID3D11Device*);
		void ClampFallbackEmission();
		// Without a PBR material, the shared targets hold nothing to shade.
		[[nodiscard]] bool HasMaterials() const noexcept;
		// Latched once per frame so every pass of a frame agrees.
		bool EnabledThisFrame() noexcept;
		settings::LiveSettings<true_pbr::kSchema> _live;
		const Settings& _settings = _live.Get();
		std::optional<engine::OwnedShaderDefineProvider> _forwardCubemapDefines;
		std::optional<engine::OwnedShaderDefineProvider> _forwardParallaxDefines;
		true_pbr::RecordTable _records;
		true_pbr::MaterialEditor _editor;
		std::unique_ptr<buffer::ConstantBuffer> _decalLane;
		std::unique_ptr<buffer::Texture2D> _glintNoise;
		// Null once the noise is filled.
		winrt::com_ptr<ID3D11ComputeShader> _glintNoiseShader;
		std::optional<true_pbr::DecalGroup> _uploadedDecalGroup;
		std::uint32_t _latchedFrame = UINT32_MAX;
		bool _latchedEnabled = false;
		std::atomic_bool _floatEmissiveRequested{ false };
		// The DXGI format of the created emissive target; 0 until it exists.
		std::atomic_uint32_t _emissiveFormat{ 0 };
		// A MIN pass clamps what native draws write to the float target.
		render::FullscreenPass _clampPass;
		winrt::com_ptr<ID3D11PixelShader> _clampShader;
		winrt::com_ptr<ID3D11BlendState> _clampBlend;
		std::atomic_uint64_t _clampFrames{ 0 };
	};
}
