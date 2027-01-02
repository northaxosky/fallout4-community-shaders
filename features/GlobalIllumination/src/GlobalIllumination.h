#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "GlobalIlluminationSettings.h"
#include "Render/Raytracing/Runtime.h"
#include "Render/Raytracing/SceneComposite.h"
#include "ShaderDefines.h"
#include "Utils/CSBuffer.h"

#include <d3d11_4.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include <winrt/base.h>

namespace cs::features
{
	class GlobalIllumination : public ShaderFeature<global_illumination::kShaderDefines>
	{
	public:
		using Settings = global_illumination::Settings;

		static GlobalIllumination* GetSingleton();

		std::string_view GetName() const override { return "GlobalIllumination"; }
		std::string_view GetDisplayName() const override { return "Global Illumination"; }
		std::string GetCategory() const override { return FeatureCategories::kRaytracing; }
		std::string GetFeatureSummary() const override
		{
			return "Global Illumination simulates indirect lighting and reflections using hardware ray tracing. Requires the Creation Engine Raytracing runtime and a DXR 1.1 GPU.";
		}

		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		[[nodiscard]] bool TracedThisFrame() const;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB&) override;
		void DrawSettings() override;
		bool HasDebugUI() const override { return true; }
		void DrawDebug() override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		void OnDebugViewSelected(std::uint32_t a_previous) noexcept override;

	private:
		GlobalIllumination() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		bool ValidateInjectionPrerequisites(std::string& a_error) override;

		// Render-thread phases.
		void OnPostDeferredPrePass();
		void OnPostForwardSky();
		// Redraws the selected debug view from its source target.
		void UpdateDebugTexture(ID3D11DeviceContext* a_context);
		[[nodiscard]] FeatureDebugTexture GetDebugTexture() const;

		// The injected passes remove the native indirect light.
		[[nodiscard]] bool WantsTrace() const noexcept { return _shadersReady && IsHealthy() && IsEnabled() && IsInjectionOperational(); }
		[[nodiscard]] render::cert::Settings BuildSettings() const;

		settings::LiveSettings<global_illumination::kSchema> _live{ { .finalize = [](const Settings&) { render::raytracing::Runtime::Get().MarkSettingsDirty(); } } };
		const Settings& _settings = _live.Get();

		render::raytracing::SceneComposite _composite;
		winrt::com_ptr<ID3D11ComputeShader> _compositeCS;
		winrt::com_ptr<ID3D11ShaderResourceView> _sceneDepth;

		// The selected debug view, converted to displayable color.
		winrt::com_ptr<ID3D11ComputeShader> _debugCS;
		winrt::com_ptr<ID3DDeviceContextState> _debugState;
		std::unique_ptr<buffer::Texture2D> _debugTexture;

		bool _shadersReady = false;
		std::optional<std::uint32_t> _tracedFrame;
	};
}
