#pragma once

#include "CreationEngineRaytracing.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "PathTracingSettings.h"
#include "Render/InteropBridge.h"

#include <d3d11_4.h>
#include <d3d12.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include <winrt/base.h>

namespace cs::features
{
	// Hardware path tracing through the Creation Engine Raytracing (CERT) runtime.
	// CERT traces the scene on a private D3D12 device; the result replaces the raster
	// scene wherever a primary ray hit, and its depth and motion vectors feed the temporal chain.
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
		bool HasDebugUI() const override { return true; }
		void DrawDebug() override;

	private:
		PathTracing() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Render-thread phases.
		void OnPreDeferredPrePass();
		void OnPostForwardSky();

		bool CreateD3D12Device(IDXGIAdapter* a_adapter, ID3D11Device* a_device);
		bool SetupResources();
		[[nodiscard]] std::pair<std::uint32_t, std::uint32_t> TraceExtent(const D3D11_TEXTURE2D_DESC& a_scene) const;
		// Wraps CERT's shared outputs; they are recreated whenever its resolution changes.
		void BindOutputs();
		// Follows the upscaler's render size.
		void UpdateTraceExtent();
		// Render thread; true once CERT is initialized with its shared textures.
		bool EnsureResources();
		void ApplySettings();
		[[nodiscard]] cert::Settings BuildSettings() const;
		// DLSS RR only when DLSS upscales on the device CERT shares with it.
		[[nodiscard]] bool RayReconstructionActive() const;
		[[nodiscard]] render::temporal::RayReconstructionInputs RayReconstructionInputs() const;
		[[nodiscard]] cert::FeatureData BuildFeatureData() const;
		void PushFeatureData();

		void UpdateSkyHemisphere(ID3D11DeviceContext* a_context);
		void Composite(ID3D11DeviceContext* a_context);
		// Trace extent and the deferred composite's fog; fog stays off without this frame's camera.
		void UpdatePassConstants(ID3D11DeviceContext* a_context);
		// Without motion vectors only the main depth is written (before the deferred prepass, for NVGodrays).
		void CopyDepthAndMotionVectors(ID3D11DeviceContext* a_context, bool a_motionVectors = true);
		void Disable(std::string a_reason) noexcept;

		settings::LiveSettings<path_tracing::kSchema> _live{ { .finalize = [this](const Settings&) { _settingsDirty.store(true, std::memory_order_release); } } };
		const Settings& _settings = _live.Get();

		cert::Api _api;

		winrt::com_ptr<ID3D11Device5> _device11;
		winrt::com_ptr<ID3D11DeviceContext4> _context11;
		winrt::com_ptr<ID3D12Device5> _device12;
		winrt::com_ptr<ID3D12CommandQueue> _directQueue;
		winrt::com_ptr<ID3D12CommandQueue> _computeQueue;
		winrt::com_ptr<ID3D12CommandQueue> _copyQueue;
		winrt::com_ptr<ID3D12Fence> _fence12;
		winrt::com_ptr<ID3D11Fence> _fence11;
		std::uint64_t _fenceValue = 0;

		using SharedTexture = render::SharedD3D11D3D12Texture;
		std::unique_ptr<SharedTexture> _skyHemisphere;
		std::unique_ptr<SharedTexture> _waterFlowMap;
		std::unique_ptr<SharedTexture> _albedo;
		std::unique_ptr<SharedTexture> _material;
		std::unique_ptr<SharedTexture> _normalRoughness;
		std::uint32_t _skyHemisphereSize = 512;

		// CERT-owned outputs, shared to D3D11.
		struct Output
		{
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
		};
		Output _depth;
		Output _motionVectors;
		Output _main;

		// The composite writes here, then copies over the scene color target.
		winrt::com_ptr<ID3D11Texture2D> _compositeTexture;
		winrt::com_ptr<ID3D11UnorderedAccessView> _compositeUAV;
		// Shared by the composite and the depth/motion copy.
		winrt::com_ptr<ID3D11Buffer> _passCB;
		winrt::com_ptr<ID3D11ComputeShader> _cubeToHemiCS;
		winrt::com_ptr<ID3D11ComputeShader> _compositeCS;
		winrt::com_ptr<ID3D11VertexShader> _fullscreenVS;
		winrt::com_ptr<ID3D11PixelShader> _copyDepthMVPS;
		winrt::com_ptr<ID3D11DepthStencilState> _depthWriteState;
		winrt::com_ptr<ID3D11BlendState> _motionBlendState;
		winrt::com_ptr<ID3D11RasterizerState> _rasterizerState;
		winrt::com_ptr<ID3D11SamplerState> _linearSampler;
		winrt::com_ptr<ID3DDeviceContextState> _passState;

		cert::Float2 _lastJitter;
		bool _loggedJitterRange = false;
		std::uint32_t _width = 0;
		std::uint32_t _height = 0;

		std::atomic_bool _settingsDirty{ true };
		bool _rendererReady = false;
		bool _resourcesReady = false;
		bool _failed = false;
		bool _appliedEnabled = false;
		bool _appliedRayReconstruction = false;
		bool _sharedDevice = false;
		bool _worldFrame = false;
		std::string _status = "Waiting for the D3D11 device.";

		struct Counters
		{
			std::atomic<std::uint64_t> executions{ 0 };
			std::atomic<std::uint32_t> lastFrame{ 0 };
		};
		Counters _counters;
	};
}
