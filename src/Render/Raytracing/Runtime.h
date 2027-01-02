#pragma once

#include "Render/InteropBridge.h"
#include "Render/Raytracing/CreationEngineRaytracing.h"
#include "Render/TemporalProvider.h"

#include <d3d11_4.h>
#include <d3d12.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <winrt/base.h>

// The host's one Creation Engine Raytracing (CERT) instance. It owns the D3D12 device, the
// D3D11/D3D12 handoff, CERT's inputs and its outputs; features own what happens around the trace.
namespace cs::render::raytracing
{
	// CERT runs one mode at a time, so each frame serves one client.
	struct Client
	{
		cert::Mode mode = cert::Mode::kNone;
		std::string_view executePass;
		// CERT has one renderer, created at launch with the first client's values.
		cert::RendererSettings renderer;
		std::function<bool()> wantsTrace;
		// Prepare replacement targets before allowing CERT to cull draws.
		std::function<bool()> prepareTrace;
		// The runtime fills in enabled, mode and debug markers, and replaces an unavailable denoiser.
		std::function<cert::Settings()> buildSettings;
		// Optional; CERT reads zeros without it.
		std::function<cert::FeatureData()> buildFeatureData;
	};

	class Runtime
	{
	public:
		// CubeToHemiCS takes the same size as its RESOLUTION define.
		static constexpr std::uint32_t kSkyHemisphereSize = 512;

		static Runtime& Get();

		// Call during a feature's Load, before it registers its own render hooks: the runtime's
		// frame setup then precedes them. False explains why CERT is unavailable.
		[[nodiscard]] bool Load(std::string& a_error);
		// Call once the feature's own hooks are in place.
		void AddClient(Client a_client);
		[[nodiscard]] bool CanConfigureRenderer(cert::Mode a_mode) const noexcept
		{
			// Inactive features can set launch options; Path Tracing loads first.
			return a_mode == cert::Mode::kPathTracing || _clients.empty() || _clients.front().mode == a_mode;
		}
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device);

		// Any thread. The serving client's settings reach CERT at the next frame.
		void MarkSettingsDirty() noexcept { _settingsDirty.store(true, std::memory_order_release); }

		[[nodiscard]] bool IsReady() const noexcept { return _resourcesReady; }
		[[nodiscard]] const std::string& Status() const noexcept { return _status; }
		// Null while CERT can denoise with DLSS Ray Reconstruction.
		[[nodiscard]] const char* RayReconstructionBlocker() const;

		// Render thread, from the deferred prepass on: the mode this frame serves.
		[[nodiscard]] bool IsServing(cert::Mode a_mode) const noexcept { return _resourcesReady && _served && _served->mode == a_mode; }
		// Traces this frame; false when nothing was traced. Global illumination reads the game's
		// G-buffer, so its client calls this after the deferred prepass.
		[[nodiscard]] bool Trace();

		[[nodiscard]] ID3D11Device5* Device() const noexcept { return _device11.get(); }
		[[nodiscard]] ID3D11DeviceContext4* Context() const noexcept { return _context11.get(); }
		// The traced top-left region of the screen-sized targets.
		[[nodiscard]] std::uint32_t Width() const noexcept { return _width; }
		[[nodiscard]] std::uint32_t Height() const noexcept { return _height; }
		[[nodiscard]] ID3D11ShaderResourceView* Depth() const noexcept { return _depth.srv.get(); }
		[[nodiscard]] ID3D11ShaderResourceView* MotionVectors() const noexcept { return _motionVectors.srv.get(); }
		[[nodiscard]] ID3D11ShaderResourceView* Main() const noexcept { return _main.srv.get(); }
		[[nodiscard]] ID3D11ShaderResourceView* SkyHemisphere() const noexcept { return _skyHemisphere->srv11.get(); }

	private:
		Runtime() = default;

		// CERT-owned output, shared to D3D11.
		struct Output
		{
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
		};
		using SharedTexture = SharedD3D11D3D12Texture;

		void BeginFrame();
		bool CreateD3D12Device(IDXGIAdapter* a_adapter, ID3D11Device* a_device);
		// Render thread; true once CERT is initialized with its shared textures.
		bool EnsureResources();
		bool SetupResources();
		void BindOutputs();
		// Follows the upscaler's render size.
		void UpdateTraceExtent();
		[[nodiscard]] const Client* SelectClient() const;
		void ApplySettings();
		[[nodiscard]] cert::Settings BuildSettings() const;
		// Other features own part of this data, so it is compared every frame rather than marked dirty.
		void PushFeatureData();
		void UpdateJitter();
		void UpdateSkyHemisphere();
		// False without this frame's camera or G-buffer.
		[[nodiscard]] bool ConvertGBuffer();
		// DLSS RR only when DLSS upscales on the device CERT shares with it.
		[[nodiscard]] bool RayReconstructionAvailable() const;
		[[nodiscard]] temporal::RayReconstructionInputs RayReconstructionInputs() const;
		void Fail(std::string a_reason) noexcept;

		cert::Api _api;
		bool _loaded = false;
		// Fixed once every feature has loaded.
		std::vector<Client> _clients;
		const Client* _served = nullptr;

		winrt::com_ptr<ID3D11Device5> _device11;
		winrt::com_ptr<ID3D11DeviceContext4> _context11;
		winrt::com_ptr<ID3D12Device5> _device12;
		winrt::com_ptr<ID3D12CommandQueue> _directQueue;
		winrt::com_ptr<ID3D12CommandQueue> _computeQueue;
		winrt::com_ptr<ID3D12CommandQueue> _copyQueue;
		winrt::com_ptr<ID3D12Fence> _fence12;
		winrt::com_ptr<ID3D11Fence> _fence11;
		std::uint64_t _fenceValue = 0;

		std::unique_ptr<SharedTexture> _skyHemisphere;
		std::unique_ptr<SharedTexture> _waterFlowMap;
		std::unique_ptr<SharedTexture> _albedo;
		std::unique_ptr<SharedTexture> _material;
		std::unique_ptr<SharedTexture> _normalRoughness;
		Output _depth;
		Output _motionVectors;
		Output _main;

		winrt::com_ptr<ID3D11ComputeShader> _cubeToHemiCS;
		winrt::com_ptr<ID3D11ComputeShader> _convertGBufferCS;
		winrt::com_ptr<ID3D11Buffer> _convertCB;
		winrt::com_ptr<ID3D11SamplerState> _linearSampler;
		winrt::com_ptr<ID3DDeviceContextState> _passState;

		bool _loggedJitterRange = false;
		bool _skyValid = false;
		std::optional<std::uint32_t> _tracedFrame;
		std::uint32_t _width = 0;
		std::uint32_t _height = 0;

		std::atomic_bool _settingsDirty{ true };
		std::optional<cert::FeatureData> _featureData;  // as last sent to CERT
		bool _rendererReady = false;
		bool _resourcesReady = false;
		bool _failed = false;
		bool _sharedDevice = false;
		bool _rayReconstruction = false;
		cert::Denoiser _denoiser = cert::Denoiser::kNone;  // as last sent to CERT
		std::string _status = "Waiting for the D3D11 device.";
	};
}
