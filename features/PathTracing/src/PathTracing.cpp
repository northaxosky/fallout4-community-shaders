#include "PathTracing.h"

#include <DearModdingUI/Client.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/RayReconstruction.h"
#include "Render/RenderHooks.h"
#include "Render/ScopedContextState.h"
#include "Render/SkyReflectionCube.h"
#include "Render/TemporalPipeline.h"
#include "Render/TemporalRenderer.h"
#include "Utils/CSUtil.h"
#include "World/Sky.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.pathtracing");

		constexpr const wchar_t* kCubeToHemiPath = L"Data\\Shaders\\FO4\\PathTracing\\CubeToHemiCS.hlsl";
		constexpr const wchar_t* kCompositePath = L"Data\\Shaders\\FO4\\PathTracing\\CompositeCS.hlsl";
		constexpr const wchar_t* kCopyDepthMVPath = L"Data\\Shaders\\FO4\\PathTracing\\CopyDepthMotionVectorsPS.hlsl";
		constexpr const wchar_t* kFullscreenVSPath = L"Data\\Shaders\\FO4\\FullscreenVS.hlsl";

		using RE::BSGraphics::RenderTargetID;

		// NG/AE platform slots the reference integration (fo4test) reads; OG keeps the logical IDs.
		struct TargetSlot
		{
			std::uint32_t ngae;
			RenderTargetID og;
		};
		constexpr TargetSlot kSceneColor{ 4, RenderTargetID::kMainCopy };  // kMainTemp: the world's final color
		constexpr TargetSlot kAlbedo{ 22, RenderTargetID::kGBufferAlbedoSpecular };
		constexpr TargetSlot kMaterial{ 24, RenderTargetID::kGBufferAmbient };  // glossiness, specular, backlight, SSS
		constexpr TargetSlot kMotionVectors{ 29, RenderTargetID::kGBufferMotionVectors };

		RE::BSGraphics::RenderTarget* ResolveTarget(const TargetSlot& a_slot)
		{
			if (REX::FModule::IsRuntimeOG())
				return cs::engine::ResolveRenderTarget(a_slot.og);
			auto* data = RE::BSGraphics::GetRendererData();
			return data && a_slot.ngae < std::size(data->renderTargets) ? &data->renderTargets[a_slot.ngae] : nullptr;
		}

		ID3D11Texture2D* TargetTexture(const TargetSlot& a_slot)
		{
			auto* target = ResolveTarget(a_slot);
			return target ? reinterpret_cast<ID3D11Texture2D*>(target->texture) : nullptr;
		}

		D3D11_TEXTURE2D_DESC Describe(ID3D11Texture2D* a_texture)
		{
			D3D11_TEXTURE2D_DESC desc{};
			a_texture->GetDesc(&desc);
			return desc;
		}

		std::uint32_t Groups(std::uint32_t a_size) { return (a_size + 7u) / 8u; }

		// One buffer for both passes; CopyDepthMotionVectorsPS declares only the leading extent.
		// The fog block matches FO4Fog::Params.
		struct PassConstants
		{
			std::uint32_t traceExtent[2];
			std::uint32_t fogEnabled;
			std::uint32_t pad;
			DirectX::XMFLOAT4X4 clipToCameraRelative;
			DirectX::XMFLOAT4 cameraRelative;
			DirectX::XMFLOAT4 distanceAndLowHeightRamps;
			DirectX::XMFLOAT4 color[4];
			DirectX::XMFLOAT4 heightRamps;
			DirectX::XMFLOAT4 sunDirection;
			DirectX::XMFLOAT4 sunColor;
		};
		static_assert(sizeof(PassConstants) % 16 == 0);

		// The deferred composite's sun glare power (BSDFCompositeShader::SetupGeometry).
		constexpr float kSunGlarePower = 8.0f;

		// The engine's cb12 fog block, as the per-frame constant writer packs it from State::fogState.
		void PackFog(const RE::BSGraphics::FogStateType& a_fog, PassConstants& a_constants)
		{
			float nearDistance = a_fog.rangeData.x;
			float farDistance = a_fog.rangeData.y;
			if (nearDistance == 0.0f && farDistance == 0.0f) {
				nearDistance = 1.0e8f;
				farDistance = 1.0e9f;
			}
			const auto ramp = [](float a_mid, float a_range) {
				float low = a_mid - a_range;
				float high = a_mid + a_range;
				if (low == 0.0f && high == 0.0f) {
					low = 1.0e8f;
					high = 1.0e9f;
				}
				return std::pair{ low, high };
			};
			const auto [lowLow, lowHigh] = ramp(a_fog.highLowRangeData.x, a_fog.highLowRangeData.y);
			const auto [highLow, highHigh] = ramp(a_fog.highLowRangeData.z, a_fog.highLowRangeData.w);
			const float distanceScale = 1.0f / (farDistance - nearDistance);
			const float lowScale = 1.0f / (lowHigh - lowLow);
			const float highScale = 1.0f / (highHigh - highLow);
			a_constants.distanceAndLowHeightRamps = { distanceScale, lowScale, nearDistance * distanceScale, lowLow * lowScale };
			a_constants.heightRamps = { lowScale, highScale, lowLow * lowScale, highLow * highScale };

			const auto linear = [](const RE::NiColor& a_color, float a_w) {
				return DirectX::XMFLOAT4{ std::pow(a_color.r, 2.2f), std::pow(a_color.g, 2.2f), std::pow(a_color.b, 2.2f), a_w };
			};
			a_constants.color[0] = linear(a_fog.nearLowColor, a_fog.power);
			a_constants.color[1] = linear(a_fog.nearHighColor, a_fog.clamp);
			a_constants.color[2] = linear(a_fog.farLowColor, a_fog.highDensityScale);
			a_constants.color[3] = linear(a_fog.farHighColor, a_fog.padding);
		}

	}

	PathTracing* PathTracing::GetSingleton()
	{
		static PathTracing instance;
		return &instance;
	}

	bool PathTracing::Configure(const toml::table& a_config, std::string& a_error)
	{
		return _live.Configure(a_config, a_error);
	}

	void PathTracing::Load()
	{
		const char* missing = nullptr;
		if (!_api.Bind(missing)) {
			FailLoad(std::format("Creation Engine Raytracing is not available ({} missing). Install and enable the Creation Engine Raytracing runtime.", missing ? missing : "unknown"));
			return;
		}

		const bool hooked =
			// CERT's texture and buffer hooks need Initialize before the first menu frame frees anything.
			cs::engine::RegisterPostResetState(*this, [this] { EnsureResources(); }) &&
			cs::engine::RegisterPreDeferredPrePass(*this, [this] { OnPreDeferredPrePass(); }) &&
			// After the sky, before water, alpha and effects draw over the path traced scene and test against its
			// depth. Ahead of the other post-sky callbacks (Upscaling's pre-alpha capture).
			cs::engine::RegisterPostForwardSky(*this, [this] { OnPostForwardSky(); }, cs::engine::HookPriority::InnermostPost);
		if (!hooked) {
			FailLoad("Path Tracing needs the deferred prepass and forward sky render hooks.");
			return;
		}

		// The sky hemisphere CERT samples on ray misses comes from the engine reflection cube.
		if (!cs::engine::RegisterSkyReflectionCubeConsumer(*this, "PathTracing", [this] { return IsEnabled() && _resourcesReady; }))
			L->warn("Sky reflection cube unavailable; the path traced sky stays black.");

		render::temporal::ray_reconstruction::SetSource([this] { return RayReconstructionInputs(); });

		L->info("Creation Engine Raytracing runtime bound");
	}

	void PathTracing::OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device)
	{
		try {
			if (!CreateD3D12Device(a_adapter, a_device))
				return;

			cert::RendererSettings rendererSettings{};
			if (!_api.InitializeRenderer(&rendererSettings, _device11.get(), _device12.get(), _directQueue.get(), _computeQueue.get(), _copyQueue.get())) {
				Disable("Creation Engine Raytracing failed to initialize its renderer; check CreationEngineRaytracing.log.");
				return;
			}
			_rendererReady = true;

			_cubeToHemiCS = cs::util::CompileComputeShader("PathTracing/CubeToHemi.CS", kCubeToHemiPath, { { "RESOLUTION", "512" } });
			_compositeCS = cs::util::CompileComputeShader("PathTracing/Composite.CS", kCompositePath);
			_fullscreenVS = cs::util::CompileVertexShader("PathTracing/Fullscreen.VS", kFullscreenVSPath);
			_copyDepthMVPS = cs::util::CompilePixelShader("PathTracing/CopyDepthMotionVectors.PS", kCopyDepthMVPath);
			if (!_cubeToHemiCS || !_compositeCS || !_fullscreenVS || !_copyDepthMVPS) {
				Disable("Path Tracing shaders failed to compile.");
				return;
			}

			D3D11_DEPTH_STENCIL_DESC depthDesc{};
			depthDesc.DepthEnable = TRUE;
			depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			depthDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;
			DX::ThrowIfFailed(a_device->CreateDepthStencilState(&depthDesc, _depthWriteState.put()));

			// Path traced motion vectors replace the game's where a primary ray hit (source alpha).
			D3D11_BLEND_DESC blendDesc{};
			auto& blend = blendDesc.RenderTarget[0];
			blend.BlendEnable = TRUE;
			blend.SrcBlend = D3D11_BLEND_SRC_ALPHA;
			blend.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			blend.BlendOp = D3D11_BLEND_OP_ADD;
			blend.SrcBlendAlpha = D3D11_BLEND_ZERO;
			blend.DestBlendAlpha = D3D11_BLEND_ONE;
			blend.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			blend.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN;
			DX::ThrowIfFailed(a_device->CreateBlendState(&blendDesc, _motionBlendState.put()));

			D3D11_RASTERIZER_DESC rasterDesc{};
			rasterDesc.FillMode = D3D11_FILL_SOLID;
			rasterDesc.CullMode = D3D11_CULL_NONE;
			rasterDesc.DepthClipEnable = FALSE;
			DX::ThrowIfFailed(a_device->CreateRasterizerState(&rasterDesc, _rasterizerState.put()));

			D3D11_SAMPLER_DESC samplerDesc{};
			samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			samplerDesc.MaxAnisotropy = 1;
			samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
			DX::ThrowIfFailed(a_device->CreateSamplerState(&samplerDesc, _linearSampler.put()));

			_passState = cs::render::CreateContextState(a_device);
			_status = "Waiting for the first world frame.";
		} catch (const std::exception& error) {
			Disable(std::format("Path Tracing setup failed: {}", error.what()));
		}
	}

	bool PathTracing::CreateD3D12Device(IDXGIAdapter* a_adapter, ID3D11Device* a_device)
	{
		if (!a_adapter || !a_device) {
			Disable("No D3D11 adapter or device.");
			return false;
		}
		DX::ThrowIfFailed(a_device->QueryInterface(IID_PPV_ARGS(_device11.put())));
		winrt::com_ptr<ID3D11DeviceContext> context;
		a_device->GetImmediateContext(context.put());
		DX::ThrowIfFailed(context->QueryInterface(IID_PPV_ARGS(_context11.put())));

		// Share the Upscaling bridge's native device so DLSS can read CERT's Ray Reconstruction guides.
		if (auto* shared = render::TemporalPipeline::Get().GetSharedD3D12Device();
			shared && SUCCEEDED(shared->QueryInterface(IID_PPV_ARGS(_device12.put())))) {
			_sharedDevice = true;
			L->info("CERT runs on the Upscaling bridge's D3D12 device");
		} else if (FAILED(D3D12CreateDevice(a_adapter, D3D_FEATURE_LEVEL_12_1, IID_PPV_ARGS(_device12.put())))) {
			Disable("This GPU has no D3D12 feature level 12_1 device.");
			return false;
		} else {
			L->info("CERT runs on a private D3D12 device; DLSS Ray Reconstruction is unavailable");
		}
		D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
		if (FAILED(_device12->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))) ||
			options5.RaytracingTier < D3D12_RAYTRACING_TIER_1_1) {
			Disable("This GPU or driver does not support DXR 1.1.");
			return false;
		}

		D3D12_COMMAND_QUEUE_DESC queueDesc{};
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		DX::ThrowIfFailed(_device12->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(_directQueue.put())));
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
		DX::ThrowIfFailed(_device12->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(_computeQueue.put())));
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_COPY;
		DX::ThrowIfFailed(_device12->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(_copyQueue.put())));
		_directQueue->SetName(L"PathTracing Direct Queue");
		_computeQueue->SetName(L"PathTracing Compute Queue");
		_copyQueue->SetName(L"PathTracing Copy Queue");

		// D3D11 and D3D12 hand the frame to each other through one shared fence.
		DX::ThrowIfFailed(_device12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(_fence12.put())));
		_fence12->SetName(L"PathTracing D3D11/D3D12 Fence");
		HANDLE fenceHandle = nullptr;
		DX::ThrowIfFailed(_device12->CreateSharedHandle(_fence12.get(), nullptr, GENERIC_ALL, nullptr, &fenceHandle));
		const HRESULT opened = _device11->OpenSharedFence(fenceHandle, IID_PPV_ARGS(_fence11.put()));
		CloseHandle(fenceHandle);
		DX::ThrowIfFailed(opened);
		return true;
	}

	bool PathTracing::SetupResources()
	{
		auto* sceneColor = TargetTexture(kSceneColor);
		auto* albedo = TargetTexture(kAlbedo);
		auto* material = TargetTexture(kMaterial);
		if (!sceneColor || !albedo || !material)
			return false;

		const auto sceneDesc = Describe(sceneColor);
		std::tie(_width, _height) = TraceExtent(sceneDesc);
		// CERT treats SetResolution as its base extent and applies the engine's
		// dynamic-resolution ratios to dispatches internally. Passing the DLSS
		// render extent here would apply the scale twice.
		_api.SetResolution(sceneDesc.Width, sceneDesc.Height);

		auto* device12 = _device12.get();
		const auto createShared = [&](D3D11_TEXTURE2D_DESC a_desc, std::string_view a_name) {
			a_desc.MipLevels = 1;
			a_desc.ArraySize = 1;
			a_desc.SampleDesc = { 1, 0 };
			a_desc.Usage = D3D11_USAGE_DEFAULT;
			a_desc.CPUAccessFlags = 0;
			a_desc.MiscFlags = 0;
			auto texture = SharedTexture::Create(_device11.get(), device12, a_desc, a_name);
			if (!texture)
				throw std::runtime_error(std::format("could not create {}", a_name));
			return texture;
		};

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = desc.Height = _skyHemisphereSize;
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		_skyHemisphere = createShared(desc, "PathTracing/SkyHemisphere");

		desc.Width = desc.Height = 320;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
		_waterFlowMap = createShared(desc, "PathTracing/WaterFlowMap");
		constexpr float kNoFlow[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
		_context11->ClearRenderTargetView(_waterFlowMap->rtv11.get(), kNoFlow);

		// CERT reads the G-buffer through copies: the engine targets are not shareable.
		auto albedoDesc = Describe(albedo);
		albedoDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		_albedo = createShared(albedoDesc, "PathTracing/Albedo");
		auto materialDesc = Describe(material);
		materialDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		_material = createShared(materialDesc, "PathTracing/Material");

		desc.Width = sceneDesc.Width;
		desc.Height = sceneDesc.Height;
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		_normalRoughness = createShared(desc, "PathTracing/NormalRoughness");

		_api.SetSkyHemisphere(_skyHemisphere->resource12.get());
		_api.SetWaterFlowMap(_waterFlowMap->resource12.get());
		_api.Initialize(BuildSettings());
		PushFeatureData();
		_appliedEnabled = IsEnabled();
		_settingsDirty.store(false, std::memory_order_release);
		_api.SetSharedTextures(_albedo->resource12.get(), _normalRoughness->resource12.get(), _material->resource12.get());

		BindOutputs();

		D3D11_BUFFER_DESC copyBufferDesc{};
		copyBufferDesc.ByteWidth = sizeof(PassConstants);
		copyBufferDesc.Usage = D3D11_USAGE_DEFAULT;
		copyBufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		DX::ThrowIfFailed(_device11->CreateBuffer(&copyBufferDesc, nullptr, _passCB.put()));

		// Same format as the scene color so the result copies straight back.
		auto compositeDesc = sceneDesc;
		compositeDesc.MipLevels = 1;
		compositeDesc.ArraySize = 1;
		compositeDesc.SampleDesc = { 1, 0 };
		compositeDesc.Usage = D3D11_USAGE_DEFAULT;
		compositeDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
		compositeDesc.CPUAccessFlags = 0;
		compositeDesc.MiscFlags = 0;
		DX::ThrowIfFailed(_device11->CreateTexture2D(&compositeDesc, nullptr, _compositeTexture.put()));
		cs::render::annotation::SetName(_compositeTexture.get(), "PathTracing/Composite");
		DX::ThrowIfFailed(_device11->CreateUnorderedAccessView(_compositeTexture.get(), nullptr, _compositeUAV.put()));

		L->info("resources ready: {}x{} trace, scene color {}x{} format {}", _width, _height,
			sceneDesc.Width, sceneDesc.Height, static_cast<unsigned>(sceneDesc.Format));
		_resourcesReady = true;
		_status = "Active.";
		return true;
	}

	cert::Settings PathTracing::BuildSettings() const
	{
		const auto& s = _settings;
		const bool enabled = IsEnabled();

		cert::Settings settings{};
		settings.enabled = enabled;
		settings.general.mode = enabled ? cert::Mode::kPathTracing : cert::Mode::kNone;
		settings.general.denoiser = s.Denoiser;
		if (s.Denoiser == cert::Denoiser::kDLSSRR && !RayReconstructionActive())
			settings.general.denoiser = cert::Denoiser::kNRDReblur;

		settings.raytracing.bounces = s.Bounces;
		settings.raytracing.samplesPerPixel = s.SamplesPerPixel;
		settings.raytracing.russianRoulette = s.RussianRoulette;

		settings.lighting.directional = s.Directional;
		settings.lighting.point = s.Point;
		settings.lighting.emissive = s.Emissive;
		settings.lighting.effect = s.Effect;
		settings.lighting.sky = s.Sky;
		settings.lighting.lodDimmer = s.LodDimmer;

		settings.material.roughness = { std::min(s.RoughnessMin, s.RoughnessMax), std::max(s.RoughnessMin, s.RoughnessMax) };
		settings.material.metalness = { std::min(s.MetalnessMin, s.MetalnessMax), std::max(s.MetalnessMin, s.MetalnessMax) };

		settings.advanced.diffuseBRDF = s.DiffuseBRDF;
		settings.advanced.hairBSDF = s.HairBSDF;
		settings.advanced.stablePlanes = s.StablePlanes;
		auto& sss = settings.advanced.sss;
		sss.enabled = s.SubsurfaceScattering;
		sss.sampleCount = s.SSSSampleCount;
		sss.maxSampleRadius = s.SSSMaxSampleRadius;
		sss.enableTransmission = s.SSSTransmission;
		sss.materialOverride = s.SSSMaterialOverride;
		sss.overrideTransmissionColor = { s.SSSTransmissionColor[0], s.SSSTransmissionColor[1], s.SSSTransmissionColor[2] };
		sss.overrideScatteringColor = { s.SSSScatteringColor[0], s.SSSScatteringColor[1], s.SSSScatteringColor[2] };
		sss.overrideScale = s.SSSScale;
		sss.overrideAnisotropy = s.SSSAnisotropy;
		settings.advanced.texLODBias = s.TexLODBias;
		settings.sharc.enabled = s.SHaRC;
		settings.restirGI.enabled = s.ReSTIRGI;
		settings.water.absorptionScale = s.WaterAbsorptionScale;

		// Disabled, nothing may be culled from the raster scene.
		settings.experimental.pathTracingCull = enabled ? s.PathTracingCull : cert::PTCullMode::kDisabled;
		settings.experimental.godrayShadows = s.Godrays == path_tracing::GodrayMode::kShadowed;
		settings.debug.markers = s.DebugMarkers;
		settings.debug.timings = s.Timings;
		return settings;
	}

	std::pair<std::uint32_t, std::uint32_t> PathTracing::TraceExtent(const D3D11_TEXTURE2D_DESC& a_scene) const
	{
		// DLSS and FSR render into the top-left of each target at the render size.
		auto [width, height] = render::TemporalPipeline::Get().Renderer().GetRenderSize();
		if (!width || !height) {
			auto* state = RE::BSGraphics::State::GetSingleton();
			width = state && state->screenWidth ? state->screenWidth : a_scene.Width;
			height = state && state->screenHeight ? state->screenHeight : a_scene.Height;
		}
		return { std::min(width, a_scene.Width), std::min(height, a_scene.Height) };
	}

	void PathTracing::BindOutputs()
	{
		cert::SharedTexture depth{}, motionVectors{}, main{};
		_api.GetSharedTextures(depth, motionVectors, main);
		if (!depth.shared || !motionVectors.shared || !main.shared)
			throw std::runtime_error("CERT returned no shared output textures");
		const auto wrap = [&](Output& a_output, ID3D11Texture2D* a_texture, DXGI_FORMAT a_viewFormat) {
			a_output = {};
			a_output.texture.copy_from(a_texture);
			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.Format = a_viewFormat == DXGI_FORMAT_UNKNOWN ? Describe(a_texture).Format : a_viewFormat;
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			srvDesc.Texture2D.MipLevels = 1;
			DX::ThrowIfFailed(_device11->CreateShaderResourceView(a_texture, &srvDesc, a_output.srv.put()));
		};
		const auto depthFormat = Describe(depth.shared).Format;
		wrap(_depth, depth.shared, depthFormat == DXGI_FORMAT_R32_TYPELESS ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_UNKNOWN);
		wrap(_motionVectors, motionVectors.shared, DXGI_FORMAT_UNKNOWN);
		wrap(_main, main.shared, DXGI_FORMAT_UNKNOWN);
	}

	void PathTracing::UpdateTraceExtent()
	{
		auto* sceneColor = TargetTexture(kSceneColor);
		if (!sceneColor)
			return;
		const auto [width, height] = TraceExtent(Describe(sceneColor));
		if (width == _width && height == _height)
			return;
		L->info("trace extent changed from {}x{} to {}x{}; CERT base extent remains native", _width, _height, width, height);
		_width = width;
		_height = height;
	}

	cert::FeatureData PathTracing::BuildFeatureData() const
	{
		// Zeroed like CERT's own copy; its Fallout 4 materials read only the hair and skin blocks.
		cert::FeatureData data{};
		auto& hair = data.hairSpecular;
		// CERT: roughness = 1 - saturate(glossiness * 0.01), albedo = saturate(albedo * baseColorMult).
		hair.enabled = _settings.HairMaterialOverride ? 1u : 0u;
		hair.hairGlossiness = _settings.HairSmoothness * 100.0f;
		hair.baseColorMult = _settings.HairAlbedoMult;
		return data;
	}

	void PathTracing::PushFeatureData()
	{
		if (!_api.UpdateFeatureData)
			return;
		auto data = BuildFeatureData();
		_api.UpdateFeatureData(&data, static_cast<std::uint32_t>(sizeof(data)));
	}

	void PathTracing::ApplySettings()
	{
		const bool enabled = IsEnabled();
		const bool rayReconstruction = RayReconstructionActive();
		if (!_settingsDirty.exchange(false, std::memory_order_acq_rel) && enabled == _appliedEnabled &&
			rayReconstruction == _appliedRayReconstruction)
			return;
		_api.UpdateSettings(BuildSettings());
		PushFeatureData();
		_appliedEnabled = enabled;
		_appliedRayReconstruction = rayReconstruction;
	}

	bool PathTracing::RayReconstructionActive() const
	{
		if (_settings.Denoiser != cert::Denoiser::kDLSSRR || !_sharedDevice || !_api.GetRRInput ||
			!render::temporal::ray_reconstruction::IsSupported())
			return false;
		const auto effective = render::TemporalPipeline::Get().GetEffectiveConfiguration();
		return effective.superResolutionEnabled && effective.superResolution == render::temporal::SuperResolutionMethod::kDLSS;
	}

	render::temporal::RayReconstructionInputs PathTracing::RayReconstructionInputs() const
	{
		if (!_resourcesReady || !IsEnabled() || !_appliedRayReconstruction || !_normalRoughness)
			return {};
		void* diffuseAlbedo = nullptr;
		void* specularAlbedo = nullptr;
		void* specularHitDistance = nullptr;
		_api.GetRRInput(diffuseAlbedo, specularAlbedo, specularHitDistance);
		return {
			.diffuseAlbedo = static_cast<ID3D12Resource*>(diffuseAlbedo),
			.specularAlbedo = static_cast<ID3D12Resource*>(specularAlbedo),
			.normalRoughness = _normalRoughness->resource12.get(),
			.specularHitDistance = static_cast<ID3D12Resource*>(specularHitDistance)
		};
	}

	void PathTracing::OnEnabledChanged(bool) noexcept
	{
		_settingsDirty.store(true, std::memory_order_release);
	}

	void PathTracing::Disable(std::string a_reason) noexcept
	{
		_resourcesReady = false;
		_failed = true;
		_status = std::move(a_reason);
		L->error("{}", _status);
	}

	void PathTracing::OnPreDeferredPrePass()
	{
		_worldFrame = false;
		if (!_rendererReady)
			return;
		try {
			if (!EnsureResources())
				return;

			UpdateTraceExtent();
			ApplySettings();

			if (!IsEnabled())
				return;

			// Shadow passes are culled too, so godrays have no sun occlusion unless CERT keeps their cascades
			const bool rasterCulled = _settings.PathTracingCull != cert::PTCullMode::kDisabled;
			if (rasterCulled && _settings.Godrays == path_tracing::GodrayMode::kDisabled)
				cs::engine::DisableGodraysThisFrame();

			// Engine jitter offsets to pixels. The upscaler writes offset = -2 * jitter * ratio / renderWidth
			// and renderWidth = screenWidth * ratio, so the ratio cancels out.
			auto* state = RE::BSGraphics::State::GetSingleton();
			if (state && state->screenWidth && state->screenHeight) {
				const float width = static_cast<float>(state->screenWidth);
				const float height = static_cast<float>(state->screenHeight);
				cert::Float2 jitter{ -state->offsetX * width * 0.5f, state->offsetY * height * 0.5f };
				// NRD rejects its whole common settings update outside [-0.5, 0.5] pixel.
				if (std::abs(jitter.x) > 0.5f || std::abs(jitter.y) > 0.5f) {
					if (!_loggedJitterRange) {
						L->warn("engine jitter ({:.3f}, {:.3f}) px is outside NRD's [-0.5, 0.5] range (offset {:.6f}, {:.6f}); clamping",
							jitter.x, jitter.y, state->offsetX, state->offsetY);
						_loggedJitterRange = true;
					}
					jitter.x = std::clamp(jitter.x, -0.5f, 0.5f);
					jitter.y = std::clamp(jitter.y, -0.5f, 0.5f);
				}
				_lastJitter = jitter;
				_api.UpdateJitter(jitter);
			}
			_api.UpdateCamera();

			UpdateSkyHemisphere(_context11.get());
			{
				cs::render::annotation::ScopedEvent event("PathTracing::Execute");
				DX::ThrowIfFailed(_context11->Signal(_fence11.get(), ++_fenceValue));
				_context11->Flush();
				DX::ThrowIfFailed(_directQueue->Wait(_fence12.get(), _fenceValue));
				_api.Execute();
				_counters.lastFrame.store(_api.PostExecution(), std::memory_order_relaxed);
				DX::ThrowIfFailed(_directQueue->Signal(_fence12.get(), ++_fenceValue));
				// Raster is culled, so D3D11 has nothing to overlap with the trace.
				DX::ThrowIfFailed(_context11->Wait(_fence11.get(), _fenceValue));
			}

			// NVGodrays downsamples the main depth right after the deferred prepass and stops its rays there.
			// Culled raster leaves it empty, so the traced depth goes in now; the full copy after the sky repeats it.
			if (rasterCulled && _settings.Godrays != path_tracing::GodrayMode::kDisabled) {
				UpdatePassConstants(_context11.get());
				CopyDepthAndMotionVectors(_context11.get(), false);
			}
			_worldFrame = true;
		} catch (const std::exception& error) {
			Disable(std::format("Path Tracing trace failed: {}", error.what()));
		}
	}

	bool PathTracing::EnsureResources()
	{
		if (_resourcesReady)
			return true;
		if (!_rendererReady || _failed)
			return false;
		try {
			return SetupResources();
		} catch (const std::exception& error) {
			Disable(std::format("Path Tracing resource setup failed: {}", error.what()));
			return false;
		}
	}

	void PathTracing::UpdatePassConstants(ID3D11DeviceContext* a_context)
	{
		PassConstants constants{};
		constants.traceExtent[0] = _width;
		constants.traceExtent[1] = _height;

		auto* state = cs::engine::GetGraphicsState();
		const auto camera = state ? cs::engine::GetCapturedWorldCameraRecord(state->frameCount) : std::nullopt;
		if (!camera) {
			a_context->UpdateSubresource(_passCB.get(), 0, nullptr, &constants, 0, 0);
			return;
		}

		constants.fogEnabled = 1;
		// CERT's depth is the unjittered clip depth of the camera-relative position.
		DirectX::XMStoreFloat4x4(&constants.clipToCameraRelative,
			DirectX::XMMatrixInverse(nullptr, DirectX::XMLoadFloat4x4(&camera->ViewProjectionUnjittered)));
		constants.cameraRelative = { camera->ViewToWorld[0].w, camera->ViewToWorld[1].w, camera->ViewToWorld[2].w, camera->PosAdjust.z };
		PackFog(state->fogState, constants);

		// The composite's glare is view space; world space gives the same dot product.
		float sunX = 0.0f, sunY = 0.0f, sunZ = 0.0f;
		if (const auto glare = cs::engine::GetSunGlare(); glare.intensity > 0.0f && cs::engine::TryGetSunDirectionWS(sunX, sunY, sunZ)) {
			constants.sunDirection = { -sunX, -sunY, -sunZ, glare.intensity };
			constants.sunColor = { glare.color.x, glare.color.y, glare.color.z, kSunGlarePower };
		} else {
			constants.sunColor.w = kSunGlarePower;
		}
		a_context->UpdateSubresource(_passCB.get(), 0, nullptr, &constants, 0, 0);
	}

	void PathTracing::OnPostForwardSky()
	{
		if (!_worldFrame || !_resourcesReady || !IsEnabled())
			return;
		_worldFrame = false;
		auto* context = _context11.get();
		try {
			UpdatePassConstants(context);
			Composite(context);
			CopyDepthAndMotionVectors(context);
			_counters.executions.fetch_add(1, std::memory_order_relaxed);
		} catch (const std::exception& error) {
			Disable(std::format("Path Tracing frame failed: {}", error.what()));
		}
	}

	void PathTracing::UpdateSkyHemisphere(ID3D11DeviceContext* a_context)
	{
		auto* cube = cs::engine::GetSkyReflectionCubeSRV();
		if (!cube)
			return;
		cs::render::annotation::ScopedEvent event("PathTracing::SkyHemisphere");
		cs::render::ScopedContextState scope(a_context, _passState.get());
		auto* sampler = _linearSampler.get();
		auto* uav = _skyHemisphere->uav11.get();
		a_context->CSSetShader(_cubeToHemiCS.get(), nullptr, 0);
		a_context->CSSetShaderResources(0, 1, &cube);
		a_context->CSSetSamplers(0, 1, &sampler);
		a_context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
		a_context->Dispatch(Groups(_skyHemisphereSize), Groups(_skyHemisphereSize), 1);
	}

	void PathTracing::Composite(ID3D11DeviceContext* a_context)
	{
		auto* target = ResolveTarget(kSceneColor);
		auto* sceneTexture = target ? reinterpret_cast<ID3D11Texture2D*>(target->texture) : nullptr;
		auto* sceneSRV = target ? reinterpret_cast<ID3D11ShaderResourceView*>(target->srView) : nullptr;
		if (!sceneTexture || !sceneSRV)
			return;
		const auto sceneDesc = Describe(sceneTexture);
		D3D11_TEXTURE2D_DESC compositeDesc{};
		_compositeTexture->GetDesc(&compositeDesc);
		if (sceneDesc.Width != compositeDesc.Width || sceneDesc.Height != compositeDesc.Height || sceneDesc.Format != compositeDesc.Format) {
			L->warn("scene color changed to {}x{}; path tracing paused", sceneDesc.Width, sceneDesc.Height);
			Disable("The scene color target changed size; restart the game to resume path tracing.");
			return;
		}

		cs::render::annotation::ScopedEvent event("PathTracing::Composite");
		{
			cs::render::ScopedContextState scope(a_context, _passState.get());
			ID3D11ShaderResourceView* srvs[] = { _main.srv.get(), sceneSRV, _depth.srv.get() };
			auto* sampler = _linearSampler.get();
			auto* uav = _compositeUAV.get();
			a_context->CSSetShader(_compositeCS.get(), nullptr, 0);
			a_context->CSSetShaderResources(0, static_cast<UINT>(std::size(srvs)), srvs);
			a_context->CSSetSamplers(0, 1, &sampler);
			a_context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
			auto* buffer = _passCB.get();
			a_context->CSSetConstantBuffers(0, 1, &buffer);
			a_context->Dispatch(Groups(compositeDesc.Width), Groups(compositeDesc.Height), 1);
		}
		a_context->CopyResource(sceneTexture, _compositeTexture.get());
	}

	void PathTracing::CopyDepthAndMotionVectors(ID3D11DeviceContext* a_context, bool a_motionVectors)
	{
		auto* motion = ResolveTarget(kMotionVectors);
		auto* motionRTV = motion ? reinterpret_cast<ID3D11RenderTargetView*>(motion->rtView) : nullptr;
		auto* motionTexture = motion ? reinterpret_cast<ID3D11Texture2D*>(motion->texture) : nullptr;
		auto* depthDSV = cs::engine::GetDepthStencilDSV(RE::BSGraphics::DepthStencilTargetID::kMain);
		if (!depthDSV || (a_motionVectors && (!motionRTV || !motionTexture)))
			return;
		// Depth only: no target bound, the shader's motion vector output is dropped.
		if (!a_motionVectors)
			motionRTV = nullptr;
		cs::render::annotation::ScopedEvent event(a_motionVectors ? "PathTracing::CopyDepthMotionVectors" : "PathTracing::CopyDepth");
		cs::render::ScopedContextState scope(a_context, _passState.get());
		D3D11_VIEWPORT viewport{};
		viewport.Width = static_cast<float>(_width);
		viewport.Height = static_cast<float>(_height);
		viewport.MaxDepth = 1.0f;
		a_context->RSSetViewports(1, &viewport);
		a_context->RSSetState(_rasterizerState.get());
		a_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		a_context->OMSetRenderTargets(motionRTV ? 1 : 0, motionRTV ? &motionRTV : nullptr, depthDSV);
		a_context->OMSetDepthStencilState(_depthWriteState.get(), 0);
		a_context->OMSetBlendState(_motionBlendState.get(), nullptr, 0xFFFFFFFF);
		a_context->VSSetShader(_fullscreenVS.get(), nullptr, 0);
		a_context->PSSetShader(_copyDepthMVPS.get(), nullptr, 0);
		ID3D11ShaderResourceView* srvs[] = { _depth.srv.get(), _motionVectors.srv.get(), _main.srv.get() };
		a_context->PSSetShaderResources(0, static_cast<UINT>(std::size(srvs)), srvs);
		auto* buffer = _passCB.get();
		a_context->PSSetConstantBuffers(0, 1, &buffer);
		a_context->Draw(3, 0);
	}

	void PathTracing::DrawSettings()
	{
		if (!_resourcesReady)
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "%s", _status.c_str());

		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "path-tracing-general", "General" }; section) {
			field(&Settings::Bounces);
			field(&Settings::SamplesPerPixel);
			field.Choice(&Settings::RussianRoulette);
			field.Choice(&Settings::Denoiser);
			if (_live.Draft().Denoiser == cert::Denoiser::kDLSSRR && _resourcesReady) {
				const char* reason = !_sharedDevice                                       ? "Ray Reconstruction needs Upscaling's D3D12 device; NRD Reblur is used instead." :
				                     !render::temporal::ray_reconstruction::IsSupported() ? "DLSS Ray Reconstruction is not available on this GPU or driver; NRD Reblur is used instead." :
				                     !_appliedRayReconstruction                           ? "Set the Upscaling method to DLSS to use Ray Reconstruction; NRD Reblur is used until then." :
				                                                                            nullptr;
				if (reason)
					dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusWarning), "%s", reason);
			}
		}
		if (const ui::Section section{ "path-tracing-lighting", "Lighting" }; section) {
			field(&Settings::Directional, { .format = "%.2f" });
			field(&Settings::Point, { .format = "%.2f" });
			field(&Settings::Emissive, { .format = "%.2f" });
			field(&Settings::Effect, { .format = "%.2f" });
			field(&Settings::Sky, { .format = "%.2f" });
			field(&Settings::LodDimmer);
		}
		if (const ui::Section section{ "path-tracing-material", "Material" }; section) {
			field(&Settings::RoughnessMin, { .format = "%.2f" });
			field(&Settings::RoughnessMax, { .format = "%.2f" });
			field(&Settings::MetalnessMin, { .format = "%.2f" });
			field(&Settings::MetalnessMax, { .format = "%.2f" });
			field.Choice(&Settings::DiffuseBRDF);
		}
		if (const ui::Section section{ "path-tracing-sss", "Subsurface Scattering" }; section) {
			field(&Settings::SubsurfaceScattering);
			if (_live.Draft().SubsurfaceScattering) {
				field(&Settings::SSSSampleCount);
				field(&Settings::SSSMaxSampleRadius, { .format = "%.2f" });
				field(&Settings::SSSTransmission);
				field(&Settings::SSSMaterialOverride);
				if (_live.Draft().SSSMaterialOverride) {
					field(&Settings::SSSTransmissionColor);
					field(&Settings::SSSScatteringColor);
					field(&Settings::SSSScale, { .format = "%.2f" });
					field(&Settings::SSSAnisotropy, { .format = "%.2f" });
				}
			}
		}
		if (const ui::Section section{ "path-tracing-hair", "Hair" }; section) {
			field.Choice(&Settings::HairBSDF);
			field(&Settings::HairMaterialOverride);
			if (_live.Draft().HairMaterialOverride) {
				field(&Settings::HairSmoothness, { .format = "%.2f" });
				field(&Settings::HairAlbedoMult, { .format = "%.2f" });
			}
		}
		if (const ui::Section section{ "path-tracing-advanced", "Advanced" }; section) {
			field(&Settings::StablePlanes);
			field(&Settings::SHaRC);
			field(&Settings::ReSTIRGI);
			field(&Settings::TexLODBias, { .format = "%.2f" });
			field(&Settings::WaterAbsorptionScale, { .format = "%.2f" });
			field.Choice(&Settings::PathTracingCull);
			if (_live.Draft().PathTracingCull != cert::PTCullMode::kDisabled)
				field.Choice(&Settings::Godrays);
		}
		if (const ui::Section section{ "path-tracing-debug", "Debug" }; section) {
			field(&Settings::DebugMarkers);
			field.Choice(&Settings::Timings);
		}
	}

	void PathTracing::DrawDebug()
	{
		dmui::ui::Text("Status: %s", _status.c_str());
		dmui::ui::Text("Trace resolution: %ux%u", _width, _height);
		dmui::ui::Text("Jitter sent to CERT: (%.3f, %.3f) px", static_cast<double>(_lastJitter.x), static_cast<double>(_lastJitter.y));
		dmui::ui::Text("Executions: %llu", static_cast<unsigned long long>(_counters.executions.load(std::memory_order_relaxed)));
		dmui::ui::Text("CERT frame: %u", _counters.lastFrame.load(std::memory_order_relaxed));
	}

	namespace
	{
		struct AutoRegister
		{
			AutoRegister() { FeatureManager::Get().Register(PathTracing::GetSingleton()); }
		};
		static AutoRegister _autoRegister;
	}
}
