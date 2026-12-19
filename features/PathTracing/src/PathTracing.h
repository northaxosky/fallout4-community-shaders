#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "PathTracingSettings.h"
#include "Render/Raytracing/Runtime.h"
#include "Render/Raytracing/SceneComposite.h"

#include <d3d11_4.h>

#include <string>

#include <winrt/base.h>

namespace cs::features
{
	// Hardware path tracing through the Creation Engine Raytracing (CERT) runtime.
	// The host runtime traces the scene; the result replaces the raster scene wherever a
	// primary ray hit, and its depth and motion vectors feed the temporal chain.
	class PathTracing : public Feature
	{
	public:
		using Settings = path_tracing::Settings;

		static PathTracing* GetSingleton();

		std::string_view GetName() const override { return "PathTracing"; }
		std::string_view GetDisplayName() const override { return "Path Tracing"; }
		std::string GetCategory() const override { return FeatureCategories::kRaytracing; }
		std::string GetFeatureSummary() const override
		{
			return "Path Tracing simulates physically accurate light transport, including global illumination, soft shadows and reflections. Requires the Creation Engine Raytracing runtime and a DXR 1.1 GPU.";
		}

		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void DrawSettings() override;

	private:
		PathTracing() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Render-thread phases.
		void OnPreDeferredPrePass();
		void OnPostForwardSky();

		[[nodiscard]] bool WantsTrace() const noexcept { return _shadersReady && _failure.empty() && IsActive() && IsEnabled(); }
		[[nodiscard]] render::cert::Settings BuildSettings() const;
		[[nodiscard]] render::cert::FeatureData BuildFeatureData() const;
		// Without motion vectors only the main depth is written (before the deferred prepass, for NVGodrays).
		void CopyDepthAndMotionVectors(ID3D11DeviceContext* a_context, bool a_motionVectors = true);
		void Disable(std::string a_reason) noexcept;

		settings::LiveSettings<path_tracing::kSchema> _live{ { .finalize = [](const Settings&) { render::raytracing::Runtime::Get().MarkSettingsDirty(); } } };
		const Settings& _settings = _live.Get();

		// Its constants also serve the depth/motion copy.
		render::raytracing::SceneComposite _composite;
		winrt::com_ptr<ID3D11ComputeShader> _compositeCS;
		winrt::com_ptr<ID3D11VertexShader> _fullscreenVS;
		winrt::com_ptr<ID3D11PixelShader> _copyDepthMVPS;
		winrt::com_ptr<ID3D11DepthStencilState> _depthWriteState;
		winrt::com_ptr<ID3D11BlendState> _motionBlendState;
		winrt::com_ptr<ID3D11RasterizerState> _rasterizerState;
		winrt::com_ptr<ID3DDeviceContextState> _passState;

		bool _shadersReady = false;
		bool _worldFrame = false;
		// Why this feature stopped tracing; the runtime reports its own failures.
		std::string _failure;
	};
}
