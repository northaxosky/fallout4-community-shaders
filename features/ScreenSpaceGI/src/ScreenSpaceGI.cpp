#include "ScreenSpaceGI.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <vector>

#include "Log.h"
#include "LogThrottle.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "RE/D/DrawWorld.h"
#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/ComputePasses.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameState.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/RenderExtents.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "Utils/DDSTexture.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.screenspacegi");
		using RT = RE::BSGraphics::RenderTargetID;
		using cs::render::ComputePasses;
		using cs::render::CreateComputeTexture;
		constexpr auto kThreeQuarter = cs::render::PresetLighting::kThreeQuarter;

		constexpr UINT WorkingPixels(UINT a_size, int a_mode)
		{
			if (a_mode == kThreeQuarter)
				return a_size == 0 ? 0 : std::max(1u, a_size * 3 / 4);
			return a_size >> a_mode;
		}

		static_assert(WorkingPixels(2560, kThreeQuarter) == 1920 && WorkingPixels(1439, kThreeQuarter) == 1079);
	}

	ScreenSpaceGI* ScreenSpaceGI::GetSingleton()
	{
		static ScreenSpaceGI instance;
		return &instance;
	}

	void ScreenSpaceGI::OnSettingsChanged(const Settings& a_previous)
	{
		// Only these fields change the shaders or history.
		if (a_previous.enableGI == _settings.enableGI && a_previous.enableExperimentalSpecularGI == _settings.enableExperimentalSpecularGI &&
			a_previous.resolutionMode == _settings.resolutionMode && a_previous.enableTemporalDenoiser == _settings.enableTemporalDenoiser)
			return;
		_recompile = true;
		QueueReset("live_settings");
	}

	void ScreenSpaceGI::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this) || !cs::engine::RegisterPrepassVertexAO()) {
			FailLoad("SSGI shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPostDeferredLightsImpl(*this, [] { GetSingleton()->OnPostDeferredLights(); GetSingleton()->Prepass(); })) {
			FailLoad("SSGI deferred lighting callback registration failed.");
			return;
		}
		// A module resident solely for presets never owns native AO. A standalone
		// module must return both switches on the render thread even if a callback
		// on another thread quarantines it before the next prepass.
		if (!IsPresetOnly() && !cs::engine::RegisterPostDeferredPrePass([] { GetSingleton()->ApplyVanillaSSAO(); }))
			L->warn("Could not register the native AO callback. Fallout 4 retains control.");
	}

	void ScreenSpaceGI::ApplyVanillaSSAO() noexcept
	{
		auto* sao = cs::engine::GetScalableAOCompute();
		if (!sao)
			return;
		const bool suppress = IsHealthy() && IsEnabled() && !Lighting().occlusion.value_or(false) &&
		                      !_settings.enableVanillaSSAO && !_failed.load() && _resourcesReady.load() && _produced.load();
		_nativeAO.Update(sao->saoToggleState, sao->isActive, sao->saoEnabled, suppress);
		_vanillaSSAOApplied = sao->saoToggleState;
	}

	void ScreenSpaceGI::ResolveLighting()
	{
		const auto& pass = Lighting();
		auto next = _settings;
		const bool preset = pass.occlusion.value_or(false);
		if (preset) {
			next.aoPower *= pass.intensity;
			// Preserve the configured AO to GI radius ratio at each working size.
			next.aoRadius *= pass.samplingRange;
			next.giRadius *= pass.samplingRange;
			// Blend the reconstructed bounce at composite time. History stores unscaled radiance.
			next.enableGI = pass.indirect > 0;
			next.enableExperimentalSpecularGI = false;
			if (pass.resolution >= 0)
				next.resolutionMode = pass.resolution;
			if (pass.samplingQuality >= 0) {
				next.numSlices = 6 - 2 * pass.samplingQuality;
				next.numSteps = 2 * next.numSlices;
			}
			if (pass.complexFilter)
				next.enableBlur = *pass.complexFilter;
			if (pass.blur >= 0)
				next.blurRadius = 1.f + pass.blur;
		}
		if (preset != _presetGI || next.enableGI != _working.enableGI || next.resolutionMode != _working.resolutionMode ||
			(next.enableBlur != _working.enableBlur && (!_compiled || !_shaders[5])) ||
			next.enableExperimentalSpecularGI != _working.enableExperimentalSpecularGI ||
			next.enableTemporalDenoiser != _working.enableTemporalDenoiser)
			_recompile = true;
		const int sourceMip = preset ? pass.sourceMip : -1;
		const bool complexAO = !preset || pass.complexOcclusion.value_or(true);
		if (_sourceMip != sourceMip || _complexAO != complexAO ||
			next.numSlices != _working.numSlices || next.numSteps != _working.numSteps ||
			next.enableBlur != _working.enableBlur || next.blurRadius != _working.blurRadius ||
			(preset && !pass.selfIntersecting) != _rejectSelf || next.aoPower != _working.aoPower || next.giStrength != _working.giStrength ||
			next.aoRadius != _working.aoRadius || next.giRadius != _working.giRadius)
			QueueReset("preset_lighting");
		_rejectSelf = preset && !pass.selfIntersecting;
		_sourceMip = sourceMip;
		_complexAO = complexAO;
		_presetGI = preset;
		_working = next;
		_bounce = next.enableGI;
		_resolution = next.resolutionMode;
		_blur = next.enableBlur;
		_temporal = next.enableTemporalDenoiser;
	}

	namespace
	{
		std::vector<std::pair<const char*, const char*>> ResolutionDefines(int a_mode)
		{
			if (a_mode == 1)
				return { { "HALF_RES", "" } };
			if (a_mode == 2)
				return { { "QUARTER_RES", "" } };
			return {};
		}
	}

	bool ScreenSpaceGI::CompileShaders()
	{
		constexpr const wchar_t* files[]{
			L"prefilterDepths.cs.hlsl", L"radianceDisocc.cs.hlsl", L"prefilterRadiance.cs.hlsl",
			L"prefilterNormal.cs.hlsl", L"gi.cs.hlsl", L"blur.cs.hlsl", L"upsample.cs.hlsl"
		};
		auto defines = ResolutionDefines(_working.resolutionMode);
		if (_working.enableTemporalDenoiser)
			defines.emplace_back("TEMPORAL_DENOISER", "");
		if (_working.enableGI)
			defines.emplace_back("GI", "");
		if (_working.enableExperimentalSpecularGI)
			defines.emplace_back("GI_SPECULAR", "");
		_prepare = cs::util::CompileComputeShader("SSGI/Prepare.CS", L"Data\\Shaders\\FO4\\ScreenSpaceGI\\Prepare.cs.hlsl", defines);
		bool ready = static_cast<bool>(_prepare);
		for (std::size_t i = 0; i < _shaders.size(); ++i) {
			// Do not let an unused kernel block an otherwise valid configuration.
			if ((i == 2 && !_working.enableGI) || (i == 5 && !_working.enableBlur) || (i == 6 && !_working.resolutionMode)) {
				_shaders[i] = nullptr;
				continue;
			}
			auto passDefines = defines;
			if (i == 0)
				passDefines.emplace_back("LINEAR_FILTER", "");
			const bool scaled = _presetGI && _working.resolutionMode == kThreeQuarter;
			const std::filesystem::path local = L"Data\\Shaders\\FO4\\ScreenSpaceGI";
			auto path = std::filesystem::path(L"Data\\Shaders\\ScreenSpaceGI") / files[i];
			if (_presetGI) {
				if (scaled)
					passDefines.emplace_back("THREE_QUARTER_RES", "");
				if (i == 0 || i == 2 || i == 3) {
					path = local / "Pyramid.cs.hlsl";
					const auto* input = i == 0 ? "SSGI_DEPTH" : (i == 2 ? "SSGI_RADIANCE" : "SSGI_NORMALS");
					passDefines.emplace_back(input, "");
				} else if (i == 1 || i == 5) {
					path = local / "Working.cs.hlsl";
					passDefines.emplace_back(i == 1 ? "SSGI_HISTORY" : "SSGI_BLUR", "");
				} else if (i == 4) {
					path = local / "Preset.cs.hlsl";
				} else if (i == 6 && _working.resolutionMode != 0) {
					path = local / "Resolve.cs.hlsl";
				}
			}
			const auto label = std::format("{}{}", _presetGI ? "Preset/" : "", std::filesystem::path(files[i]).string());
			_shaders[i] = cs::util::CompileComputeShader(std::format("SSGI/{}.CS", label), path.c_str(), passDefines);
			ready &= static_cast<bool>(_shaders[i]);
		}
		_compiled = ready;
		_recompile = false;
		_preview.reset();
		QueueReset("shader_configuration");
		return ready;
	}

	void ScreenSpaceGI::QueueReset(const char* a_reason) noexcept
	{
		_resetReason = a_reason;
		_queuedReset = true;
	}

	void ScreenSpaceGI::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		try {
			_constants = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc<SSGICB>());
			_consumer = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc<ConsumerCB>());
			_consumerData.reset();
			_constants->SetName("SSGI/Constants.Buffer");
			_consumer->SetName("SSGI/Consumer.Buffer");
			_noise = cs::util::LoadDDSTexture(a_device, L"Data\\Shaders\\ScreenSpaceGI\\fast_2uges.dds", "SSGI/Noise.SRV");
			// A preset can start in post-only mode or never request GI. The first
			// enabled deferred pass knows the actual preset and working resolution.
			if (IsPresetOnly()) {
				_recompile = true;
				return;
			}
			ResolveLighting();
			_failed = !CompileShaders() || !_prepare;
		} catch (const std::exception& e) {
			_failed = true;
			L->error("SSGI initialization failed: {}", e.what());
		}
	}

	void ScreenSpaceGI::EnsurePrepareResources(Resources& a_resources, UINT a_width, UINT a_height)
	{
		const bool specular = _working.enableExperimentalSpecularGI;
		if (!a_resources.normalGloss || a_resources.normalGlossSpecular != specular) {
			a_resources.normalGloss = CreateComputeTexture(a_width, a_height,
				specular ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R16G16_FLOAT, "SSGI/NormalGloss");
			a_resources.normalGlossSpecular = specular;
		}
		if (_working.enableGI) {
			if (!a_resources.diffuse)
				a_resources.diffuse = CreateComputeTexture(a_width, a_height, DXGI_FORMAT_R11G11B10_FLOAT, "SSGI/Diffuse");
		} else {
			a_resources.diffuse.reset();
		}
		// Only GI_SPECULAR kernels touch the specular history.
		if (specular && !a_resources.specular[0]) {
			const float clear[4]{};
			auto* context = cs::engine::GetImmediateContext();
			TexturePair specularHistory;
			for (UINT i = 0; i < 2; ++i) {
				specularHistory[i] = CreateComputeTexture(a_width, a_height, DXGI_FORMAT_R16G16B16A16_FLOAT, std::format("SSGI/Specular[{}]", i));
				context->ClearUnorderedAccessViewFloat(specularHistory[i]->uav.get(), clear);
			}
			a_resources.specular = std::move(specularHistory);
		} else if (!specular) {
			a_resources.specular = {};
		}
	}

	bool ScreenSpaceGI::EnsureResources()
	{
		auto* state = cs::engine::GetGraphicsState();
		if (!state || !state->screenWidth || !state->screenHeight)
			return false;
		const UINT width = state->screenWidth, height = state->screenHeight;
		try {
			if (_resourcesReady && width == _width && height == _height) {
				EnsurePrepareResources(_textures, width, height);
				return true;
			}
			_resourcesReady = false;
			Resources resources;
			auto* device = cs::engine::GetDevice();
			const auto mip = [&](MipTexture& a_texture, DXGI_FORMAT a_format, const char* a_name) {
				a_texture.texture = CreateComputeTexture(width, height, a_format, a_name, 5);
				// Mips the target cannot hold keep null UAVs, which the passes bind as no-ops.
				for (UINT i = 0; i < a_texture.texture->desc.MipLevels; ++i) {
					D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
					desc.Format = a_format;
					desc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
					desc.Texture2D.MipSlice = i;
					DX::ThrowIfFailed(device->CreateUnorderedAccessView(a_texture.texture->resource.get(), &desc, a_texture.uavs[i].put()));
					cs::render::annotation::SetName(a_texture.uavs[i].get(), std::format("{}[{}].UAV", a_name, i));
				}
			};
			mip(resources.depth, DXGI_FORMAT_R16_FLOAT, "SSGI/Depth");
			mip(resources.normals, DXGI_FORMAT_R8G8_UNORM, "SSGI/Normal");
			mip(resources.radiance, DXGI_FORMAT_R11G11B10_FLOAT, "SSGI/Radiance");
			EnsurePrepareResources(resources, width, height);
			resources.radianceTemp = CreateComputeTexture(width, height, DXGI_FORMAT_R11G11B10_FLOAT, "SSGI/RadianceTemp");
			resources.previousGeometry = CreateComputeTexture(width, height, DXGI_FORMAT_R11G11B10_FLOAT, "SSGI/PreviousGeometry");
			const auto pair = [&](TexturePair& a_pair, DXGI_FORMAT a_format, const char* a_name) {
				for (UINT i = 0; i < 2; ++i)
					a_pair[i] = CreateComputeTexture(width, height, a_format, std::format("{}[{}]", a_name, i));
			};
			pair(resources.ao, DXGI_FORMAT_R16_UNORM, "SSGI/AO");
			resources.aoOutput = CreateComputeTexture(width, height, DXGI_FORMAT_R16_UNORM, "SSGI/AOOutput");
			pair(resources.accumulation, DXGI_FORMAT_R8_UNORM, "SSGI/Accumulation");
			pair(resources.luma, DXGI_FORMAT_R16G16B16A16_FLOAT, "SSGI/Luma");
			pair(resources.chroma, DXGI_FORMAT_R16G16_FLOAT, "SSGI/Chroma");
			_textures = std::move(resources);
			_width = width;
			_height = height;
			_preview.reset();
			++_generation;
			_lastAO = _lastGI = _lastAccum = _outputAO = _outputGI = 0;
			QueueReset("resource_recreation");
			const float clear[4]{};
			auto* context = cs::engine::GetImmediateContext();
			cs::render::annotation::ScopedEvent timing("ScreenSpaceGI::ClearHistory");
			for (auto* textures : { &_textures.ao, &_textures.accumulation, &_textures.luma, &_textures.chroma })
				for (auto& texture : *textures)
					context->ClearUnorderedAccessViewFloat(texture->uav.get(), clear);
			context->ClearUnorderedAccessViewFloat(_textures.previousGeometry->uav.get(), clear);
			context->ClearUnorderedAccessViewFloat(_textures.aoOutput->uav.get(), clear);
			_resourcesReady = true;
			return true;
		} catch (const std::exception& e) {
			_failed = true;
			L->error("SSGI resource creation failed: {}", e.what());
			return false;
		}
	}

	void ScreenSpaceGI::UpdateConstants(const cs::engine::WorldCameraRecord& a_camera,
		UINT a_width, UINT a_height)
	{
		SSGICB data{};
		// FO4: b1 is column-major, so native row-vector storage supplies its transpose.
		data.PrevInvViewMat = _previousViewInverse;
		_previousViewInverse = a_camera.ViewInverse;
		data.NDCToViewMul = { 2.0f / a_camera.Projection._11, -2.0f / a_camera.Projection._22, 0, 0 };
		data.NDCToViewAdd = { -1.0f / a_camera.Projection._11, 1.0f / a_camera.Projection._22, 0, 0 };
		data.TexDim = { static_cast<float>(_width), static_cast<float>(_height) };
		data.RcpTexDim = { 1.0f / _width, 1.0f / _height };
		data.FrameDim = { static_cast<float>(a_width), static_cast<float>(a_height) };
		data.RcpFrameDim = { 1.0f / a_width, 1.0f / a_height };
		data.NumSlices = static_cast<UINT>(_working.numSlices);
		data.NumSteps = static_cast<UINT>(_working.numSteps);
		// The preset kernel measures the footprint in working pixels.
		data.MinScreenRadius = _working.minScreenRadius * (_presetGI ? WorkingPixels(a_width, _working.resolutionMode) : a_width);
		data.EffectRadius = (std::max)({ 1.f, _working.aoRadius, _working.giRadius });
		data.AORadius = _working.aoRadius / data.EffectRadius;
		data.GIRadius = _working.giRadius / data.EffectRadius;
		data.Thickness = _working.thickness;
		data.DepthFadeRange = { _working.depthFadeRange[0], _working.depthFadeRange[1] };
		data.DepthFadeScaleConst = 1.0f / (data.DepthFadeRange.y - data.DepthFadeRange.x);
		data.GISaturation = _working.giSaturation;
		data.GIDistanceCompensation = _working.giDistanceCompensation;
		data.GICompensationMaxDist = _presetGI ? _working.giRadius : _working.aoRadius;
		data.AOPower = _working.aoPower;
		data.GIStrength = _working.giStrength;
		data.DepthDisocclusion = _working.depthDisocclusion;
		data.NormalDisocclusion = _working.normalDisocclusion;
		data.MaxAccumFrames = static_cast<UINT>(_working.maxAccumFrames);
		data.BlurRadius = _working.blurRadius;
		data.DistanceNormalisation = _working.distanceNormalisation;
		_constants->Update(data);
	}

	void ScreenSpaceGI::OnPostDeferredLights()
	{
		auto* state = cs::engine::GetGraphicsState();
		auto* context = cs::engine::GetImmediateContext();
		if (!state || !context)
			return;
		if (_hasFrame && _lastFrame == state->frameCount) {
			++_repeats;
			return;
		}
		_hasFrame = true;
		_lastFrame = state->frameCount;
		_produced = false;
		_binds = 0;
		_historyUsed = false;
		_cameraReady = false;
		_tiledAvailable = false;
		_motionAvailable = false;
		if (const auto resets = cs::render::GetFrameState().resets)
			QueueReset(cs::render::ResetLabel(resets));
		if (!IsEnabled()) {
			if (_resourcesReady && ++_idleFrames > kReleaseIdleFrames) {
				_resourcesReady = false;
				_textures = {};
				_preview.reset();
			}
			return;
		}
		_idleFrames = 0;
		ResolveLighting();
		if (_recompile && !CompileShaders()) {
			_failed = true;
			return;
		}
		if (!_compiled || !_noise || !_constants || !_consumer || !EnsureResources())
			return;
		const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
		_cameraReady = camera.has_value();
		const bool tiled = RE::DrawWorld::QTiledLighting();
		auto* depth = cs::render::GetCanonicalSceneDepthSRV();
		auto* normals = cs::engine::GetRenderTargetSRV(RT::kGBufferNormal);
		// FO4: GBufferAmbient carries glossiness, specular, backlighting and SSS.
		auto* material = cs::engine::GetRenderTargetSRV(RT::kGBufferAmbient);
		auto* albedo = cs::engine::GetRenderTargetSRV(RT::kGBufferAlbedoSpecular);
		auto* emissive = cs::engine::GetRenderTargetSRV(RT::kGBufferEmissive);
		auto* diffuse = cs::engine::GetRenderTargetSRV(RT::kDiffuseLight);
		auto* diffuseB = cs::engine::GetRenderTargetSRV(RT::kDiffuseLightTiled);
		auto* specular = cs::engine::GetRenderTargetSRV(RT::kDiffuseSpecular);
		auto* specularB = cs::engine::GetRenderTargetSRV(RT::kDiffuseSpecularTiled);
		auto* motion = cs::engine::GetRenderTargetSRV(RT::kGBufferMotionVectors);
		_motionAvailable = motion != nullptr;
		_tiledAvailable = diffuseB != nullptr;
		if (!camera || !depth || !normals || !material || (_working.enableTemporalDenoiser && !motion) ||
			(_working.enableGI && (!albedo || !emissive || !diffuse || !specular || (tiled && (!diffuseB || !specularB)))) ||
			!cs::render::IsSharedDataReady()) {
			QueueReset("missing_inputs");
			return;
		}
		_tiled = tiled;
		const auto origin = cs::engine::CameraWorldOrigin(*camera);
		const auto previous = cs::engine::CameraPreviousWorldOrigin(*camera);
		_origin[0] = origin.x;
		_origin[1] = origin.y;
		_origin[2] = origin.z;
		_previousOrigin[0] = previous.x;
		_previousOrigin[1] = previous.y;
		_previousOrigin[2] = previous.z;
		const auto render = cs::render::GetRenderResolution().render;
		const UINT width = render.width;
		const UINT height = render.height;
		const UINT internalWidth = WorkingPixels(width, _working.resolutionMode);
		const UINT internalHeight = WorkingPixels(height, _working.resolutionMode);
		if (!internalWidth || !internalHeight)
			return;
		// FO4: dynamic resolution keeps allocation size, so history layout shifts.
		if (_lastFrameSize[0] && (width != _lastFrameSize[0] || height != _lastFrameSize[1]))
			QueueReset("render_size_change");
		_lastFrameSize[0] = width;
		_lastFrameSize[1] = height;
		_workingWidth = internalWidth;
		_workingHeight = internalHeight;

		try {
			cs::engine::ComputeOMScope scope(context, 8, 2, 6, 2);
			cs::render::ScopedComputeSharedDataBinding substrate(context);
			const bool reset = _queuedReset.exchange(false);
			_historyUsed = !reset && _working.enableTemporalDenoiser;
			if (reset) {
				cs::render::annotation::ScopedEvent timing("ScreenSpaceGI::ResetAccumulation");
				const float clear[4]{};
				for (auto& texture : _textures.accumulation)
					context->ClearUnorderedAccessViewFloat(texture->uav.get(), clear);
				++_resetCount;
			}
			UpdateConstants(*camera, width, height);
			auto* cb = _constants->CB();
			context->CSSetConstantBuffers(1, 1, &cb);
			UpdateConsumer(true, tiled);
			ID3D11SamplerState* samplers[]{ cs::render::GetPointClampSampler(), cs::render::GetLinearClampSampler() };
			context->CSSetSamplers(0, 2, samplers);
			ComputePasses pass(context, cs::render::kSsgiConsumerSlot.first, _consumer->CB());
			cs::render::annotation::ScopedEvent generation("ScreenSpaceGI::Generate", false);
			auto& t = _textures;
			const auto specularSRV = [&](UINT a_index) { return t.specular[a_index] ? t.specular[a_index]->srv.get() : nullptr; };
			const auto specularUAV = [&](UINT a_index) { return t.specular[a_index] ? t.specular[a_index]->uav.get() : nullptr; };
			// FO4: prepare native normals and current shaded diffuse before the GI passes.
			pass.Run(_prepare.get(), { normals, material, albedo, diffuse, tiled ? diffuseB : nullptr, emissive, specular, tiled ? specularB : nullptr },
				{ t.normalGloss->uav.get(), t.diffuse ? t.diffuse->uav.get() : nullptr }, width, height, 8, "ScreenSpaceGI::Prepare");
			const auto prefilter = [&](UINT a_shader, ID3D11ShaderResourceView* a_input, MipTexture& a_output, UINT a_width, UINT a_height, const char* a_name) {
				pass.Run(_shaders[a_shader].get(), { a_input }, { a_output.uavs[0].get(), a_output.uavs[1].get(), a_output.uavs[2].get(), a_output.uavs[3].get(), a_output.uavs[4].get() }, a_width, a_height, 16, a_name);
			};
			prefilter(0, depth, t.depth, width, height, "ScreenSpaceGI::PrefilterDepths");
			UINT ao = _lastAO, gi = _lastGI;
			pass.Run(_shaders[1].get(), { t.diffuse ? t.diffuse->srv.get() : nullptr, t.depth.texture->srv.get(), t.normalGloss->srv.get(), t.previousGeometry->srv.get(), motion, t.accumulation[_lastAccum]->srv.get(), t.ao[ao]->srv.get(), t.luma[gi]->srv.get(), t.chroma[gi]->srv.get(), specularSRV(ao), depth },
				{ t.radianceTemp->uav.get(), t.accumulation[!_lastAccum]->uav.get(), t.ao[!ao]->uav.get(),
					t.luma[!gi]->uav.get(), t.chroma[!gi]->uav.get(), specularUAV(!ao) },
				internalWidth, internalHeight, 8, "ScreenSpaceGI::RadianceDisocc");
			// gi.cs reads the radiance mips only under GI.
			if (_working.enableGI)
				prefilter(2, t.radianceTemp->srv.get(), t.radiance, internalWidth, internalHeight, "ScreenSpaceGI::PrefilterRadiance");
			ao = !ao;
			gi = !gi;
			_lastAccum = !_lastAccum;
			prefilter(3, t.normalGloss->srv.get(), t.normals, internalWidth, internalHeight, "ScreenSpaceGI::PrefilterNormals");
			pass.Run(_shaders[4].get(), { t.depth.texture->srv.get(), t.normalGloss->srv.get(), t.radiance.texture->srv.get(), _noise.get(), t.accumulation[_lastAccum]->srv.get(), t.luma[gi]->srv.get(), t.chroma[gi]->srv.get(), specularSRV(ao), t.normals.texture->srv.get(), t.ao[ao]->srv.get() },
				{ t.ao[!ao]->uav.get(), t.luma[!gi]->uav.get(), t.chroma[!gi]->uav.get(),
					specularUAV(!ao), t.previousGeometry->uav.get(), t.aoOutput->uav.get() },
				internalWidth, internalHeight, 8, "ScreenSpaceGI::GI");
			ao = !ao;
			gi = !gi;
			_lastAO = ao;
			_lastGI = gi;
			if (_working.enableBlur) {
				pass.Run(_shaders[5].get(), { t.depth.texture->srv.get(), t.normalGloss->srv.get(), t.accumulation[_lastAccum]->srv.get(), t.luma[gi]->srv.get(), t.chroma[gi]->srv.get() },
					{ t.accumulation[!_lastAccum]->uav.get(), t.luma[!gi]->uav.get(), t.chroma[!gi]->uav.get() },
					internalWidth, internalHeight, 8, "ScreenSpaceGI::Blur");
				gi = !gi;
				_lastGI = gi;
				_lastAccum = !_lastAccum;
			}
			if (_working.resolutionMode != 0) {
				pass.Run(_shaders[6].get(), { t.depth.texture->srv.get(), t.ao[ao]->srv.get(), t.luma[gi]->srv.get(), t.chroma[gi]->srv.get(), specularSRV(ao) },
					{ t.aoOutput->uav.get(), t.luma[!gi]->uav.get(), t.chroma[!gi]->uav.get(), specularUAV(!ao) },
					width, height, 8, "ScreenSpaceGI::Upsample");
				ao = !ao;
				gi = !gi;
			}
			_outputAO = ao;
			_outputGI = gi;
			_produced = true;
			_failed = false;
			if (SelectedView() > DebugView::kOcclusion)
				RenderPreview(context, gi);
		} catch (const std::exception& e) {
			QueueReset("generation_failed");
			_failed = true;
			CS_LOG_EVERY_MS(L, 2000, spdlog::level::err, "SSGI generation failed: {}", e.what());
		}
	}

	void ScreenSpaceGI::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		// A known producer failure must not change grass colours in DFPrepass.
		a_fo4.EnabledScreenSpaceGI = !_failed.load();
	}

	void ScreenSpaceGI::UpdateConsumer(bool a_enabled, bool a_tiled)
	{
		const auto& pass = Lighting();
		const bool preset = pass.occlusion.value_or(false);
		const auto taps = preset && (pass.complexFilter || pass.blur >= 0) ? (pass.complexFilter.value_or(false) ? 8u : 4u) : 0u;
		const auto defaultMip = _working.resolutionMode == kThreeQuarter ? 0 : _working.resolutionMode;
		const ConsumerCB data{ a_enabled, a_tiled, _working.enableExperimentalSpecularGI, preset ? pass.amount : 1.f,
			preset ? pass.indirect : 1.f, preset, preset && pass.combined, preset && !pass.selfIntersecting,
			_complexAO, static_cast<std::uint32_t>(_sourceMip >= 0 ? _sourceMip : defaultMip),
			pass.blur < 0 ? 1.f : 1.f + pass.blur, taps, _lastFrameSize[0], _lastFrameSize[1] };
		_indirect = a_enabled && _working.enableGI ? data.Indirect : 0.f;
		if (_consumerData == data)
			return;
		_consumer->Update(data);
		_consumerData = data;
	}

	void ScreenSpaceGI::Prepass()
	{
		BindComposition(cs::engine::GetImmediateContext());
	}

	void ScreenSpaceGI::BindComposition(ID3D11DeviceContext* a_context)
	{
		if (!a_context || !_consumer)
			return;
		const auto* state = cs::engine::GetGraphicsState();
		const bool ready = IsEnabled() && _produced && state && _hasFrame && _lastFrame == state->frameCount;
		UpdateConsumer(ready, _tiled);
		auto* cb = _consumer->CB();
		cs::engine::BindFrameConstantBuffers(a_context, cs::engine::ShaderStage::kPixel, cs::render::kSsgiConsumerSlot.first, 1, &cb);
		ID3D11ShaderResourceView* views[cs::render::kSsgiCompositionSlot.count]{};
		if (ready) {
			auto& t = _textures;
			views[0] = t.aoOutput->srv.get();
			views[1] = t.luma[_outputGI]->srv.get();
			views[2] = t.chroma[_outputGI]->srv.get();
			views[3] = t.normalGloss->srv.get();
		}
		cs::engine::BindFrameShaderResources(a_context, cs::engine::ShaderStage::kPixel, cs::render::kSsgiCompositionSlot.first, cs::render::kSsgiCompositionSlot.count, views);
		auto* specular = ready && _textures.specular[_outputAO] ? _textures.specular[_outputAO]->srv.get() : nullptr;
		cs::engine::BindFrameShaderResources(a_context, cs::engine::ShaderStage::kPixel, cs::render::kSsgiSpecularSlot.first, 1, &specular);
		++_binds;
	}

	std::span<const FeatureDebugView> ScreenSpaceGI::GetDebugViews() const noexcept
	{
		static constexpr auto view = [](std::string_view a_id, std::string_view a_label) {
			return FeatureDebugView{ .id = a_id, .label = a_label, .textureProvider = [](const Feature& a_feature) {
										return static_cast<const ScreenSpaceGI&>(a_feature).GetDebugTexture();
									} };
		};
		static constexpr std::array views{
			view("occlusion", "Occlusion preview"),
			view("bounce", "Bounce light"),
			view("radiance", "Radiance (light that can bounce)"),
			view("depth", "Depth (white at Depth Fade Far)"),
			view("normals", "View-space normals"),
			view("history", "Accumulated frames (white at the maximum)")
		};
		return views;
	}

	void ScreenSpaceGI::OnDebugViewSelected(std::uint32_t a_previous) noexcept
	{
		if (a_previous == GetDebugView())
			return;
		_preview.reset();
		_previewCS = nullptr;
	}

	std::string_view ScreenSpaceGI::DebugViewUnavailable() const noexcept
	{
		if (!_resourcesReady)
			return "Buffer not allocated.";
		const auto view = SelectedView();
		if ((view == DebugView::kBounce || view == DebugView::kRadiance) && !_working.enableGI)
			return "Indirect Lighting is off.";
		if (view == DebugView::kHistory && !_working.enableTemporalDenoiser)
			return "Temporal Denoiser is off.";
		return {};
	}

	FeatureDebugTexture ScreenSpaceGI::GetDebugTexture() const
	{
		if (const auto reason = DebugViewUnavailable(); !reason.empty())
			return { .unavailableText = reason };
		if (SelectedView() == DebugView::kOcclusion)
			return { .texture = _textures.aoOutput->srv.get(), .width = _width, .height = _height };
		constexpr std::string_view pending = "Preview not drawn yet.";
		return _preview ? _preview->GetDebugTexture(pending) : FeatureDebugTexture{ .unavailableText = pending };
	}

	void ScreenSpaceGI::RenderPreview(ID3D11DeviceContext* a_context, UINT a_gi)
	{
		if (!DebugViewUnavailable().empty())
			return;
		struct Source
		{
			const char* define;
			std::array<ID3D11ShaderResourceView*, 3> srvs{};
		};
		const auto& t = _textures;
		const auto source = [&]() -> Source {
			switch (SelectedView()) {
			case DebugView::kBounce:
				return { "PREVIEW_BOUNCE", { t.luma[a_gi]->srv.get(), t.chroma[a_gi]->srv.get(), t.normalGloss->srv.get() } };
			case DebugView::kRadiance:
				return { "PREVIEW_RADIANCE", { t.radiance.texture->srv.get() } };
			case DebugView::kDepth:
				return { "PREVIEW_DEPTH", { t.depth.texture->srv.get() } };
			case DebugView::kNormals:
				return { "PREVIEW_NORMALS", { t.normalGloss->srv.get() } };
			default:
				return { "PREVIEW_HISTORY", { t.accumulation[_lastAccum]->srv.get() } };
			}
		}();
		// A failed compile leaves the preview empty until the view changes.
		if (!_preview) {
			auto defines = ResolutionDefines(_working.resolutionMode);
			defines.emplace_back(source.define, "");
			_previewCS = cs::util::CompileComputeShader("SSGI/Preview.CS", L"Data\\Shaders\\FO4\\ScreenSpaceGI\\PreviewCS.hlsl", defines);
			_preview.emplace().Create(cs::engine::GetDevice(), _width, _height, "SSGI/Preview");
		}
		cs::render::annotation::ScopedEvent timing("ScreenSpaceGI::Preview");
		a_context->CSSetShaderResources(1, 2, &source.srvs[1]);
		_preview->Convert(a_context, _previewCS.get(), source.srvs[0]);
	}

	void ScreenSpaceGI::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		if (!IsPresetOnly())
			a_sink.Field("vanilla_ssao_applied", _vanillaSSAOApplied.load());
		a_sink.Field("bounce_scale", _indirect.load());
		a_sink.Field("resources_ready", _resourcesReady.load())
			.Field("resource_init_failed", _failed.load())
			.Field("ao_produced", _produced.load())
			.Field("ao_denoised", _produced && _temporal.load())
			.Field("bounce_produced", _produced && _bounce.load())
			.Field("bounce_denoised", _produced && _bounce.load() && _blur.load())
			.Field("normal_bound", _binds > 0 && _produced)
			.Field("history_valid", _produced && _historyUsed)
			.Field("motion_available", _motionAvailable.load())
			.Field("temporal_dispatches", static_cast<std::int64_t>(_produced && _temporal.load() ? 2 + _blur.load() : 0))
			.Field("reset_count", static_cast<std::int64_t>(_resetCount.load()))
			.Field("last_reset_reason", std::string_view(_resetReason.load()))
			.Field("tiled_b_available", _tiledAvailable.load())
			.Field("tiled_lighting_active", _tiled.load())
			.Field("camera_ready", _cameraReady.load())
			.Field("camera_origin", std::format("{} {} {}", _origin[0].load(), _origin[1].load(), _origin[2].load()))
			.Field("camera_previous_origin", std::format("{} {} {}", _previousOrigin[0].load(), _previousOrigin[1].load(), _previousOrigin[2].load()))
			.Field("radiance_source_count", static_cast<std::int64_t>(_produced && _bounce.load() ? (_tiled ? 2 : 1) : 0))
			.Field("composition_binds", static_cast<std::int64_t>(_binds.load()))
			.Field("repeat_callbacks", static_cast<std::int64_t>(_repeats.load()))
			.Field("resolution_mode", static_cast<std::int64_t>(_resolution.load()))
			.Field("generation", static_cast<std::int64_t>(_generation))
			.Dimensions("allocated", _width, _height)
			.Dimensions("working", _produced ? _workingWidth.load() : 0, _produced ? _workingHeight.load() : 0);
	}

	void ScreenSpaceGI::DrawSettings()
	{
		static bool showAdvanced = false;
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		const auto preset = [&](int a_slices, int a_steps, int a_resolution, bool a_gi) {
			auto& draft = field.Values();
			draft.numSlices = a_slices;
			draft.numSteps = a_steps;
			if (a_resolution >= 0)
				draft.resolutionMode = a_resolution;
			draft.enableBlur = true;
			draft.enableGI = a_gi;
			edit.Apply({ true, true });
		};
		if (const ui::Section section{ "ssgi-toggles", { .title = "Toggles" } }; section) {
			ui::EditSetting({ "ssgi-show-advanced", { .label = "Show Advanced Options" } }, showAdvanced, false);
			{
				const ui::Disabled off{ !IsSwitchedOn() };
				field(&Settings::enableGI, { .label = "Indirect Lighting (IL)" });
			}
			field(&Settings::enableVanillaSSAO, { .label = "Vanilla SSAO" });
			if (showAdvanced)
				field(&Settings::enableExperimentalSpecularGI, { .label = "(Experimental) HQ Specular IL" });
		}
		if (const ui::Section section{ "ssgi-quality", { .title = "Quality/Performance" } }; section) {
			const ui::Disabled off{ !IsSwitchedOn() };
			struct Preset
			{
				const char* label;
				int slices;
				int steps;
				int resolution;
				bool gi;
			};
			static constexpr std::array presets{
				Preset{ "AO only", 1, 6, -1, false },
				Preset{ "Low", 10, 12, 2, true },
				Preset{ "Standard", 4, 8, 1, true },
				Preset{ "Extreme", 4, 8, 0, true },
				Preset{ "Reference", 8, 10, 0, true }
			};
			static constexpr std::array resolutionNames{ "full", "half", "quarter" };
			// Both sides of a slice are sampled; each step down quarters the pixels.
			const auto describe = [&](const Preset& a_preset) {
				const int resolution = a_preset.resolution < 0 ? _live.Draft().resolutionMode : a_preset.resolution;
				return std::format("{} slice{}, {} steps, {} resolution, {}. {:g} samples per screen pixel.",
					a_preset.slices, a_preset.slices == 1 ? "" : "s", a_preset.steps, resolutionNames[resolution],
					a_preset.gi ? "with indirect lighting" : "no indirect lighting",
					static_cast<float>(2 * a_preset.slices * a_preset.steps) / static_cast<float>(1 << 2 * resolution));
			};
			// Presets are shortcuts; any other combination reads as Custom.
			std::uint32_t current = 0;
			std::vector<ui::Option<std::uint32_t>> presetOptions{ { 0, "Custom", false } };
			for (std::uint32_t i = 0; i < presets.size(); ++i) {
				const auto& p = presets[i];
				presetOptions.push_back({ i + 1, p.label, true, describe(p) });
				if (!current && _live.Draft().numSlices == p.slices && _live.Draft().numSteps == p.steps &&
					_live.Draft().enableGI == p.gi && _live.Draft().enableBlur &&
					(p.resolution < 0 || _live.Draft().resolutionMode == p.resolution))
					current = i + 1;
			}
			if (ui::PickChoice({ "ssgi-preset", { .label = "Preset", .help = "Sets quality, resolution and Indirect Lighting together." } },
					current, presetOptions)) {
				const auto& p = presets[current - 1];
				preset(p.slices, p.steps, p.resolution, p.gi);
			}
			if (showAdvanced) {
				field(&Settings::numSlices, { .label = "Slices" });
				field(&Settings::numSteps, { .label = "Steps Per Slice" });
			}
			static const std::array resolutions{
				ui::Option<int>{ 0, "Full" },
				ui::Option<int>{ 1, "Half" },
				ui::Option<int>{ 2, "Quarter" }
			};
			field.Choice(&Settings::resolutionMode, resolutions, { .label = "Resolution", .help = "Resolution of the bounced light. Lower is faster." });
		}
		if (const ui::Section section{ "ssgi-visual", { .title = "Visual" } }; section) {
			const ui::Disabled off{ !IsSwitchedOn() };
			field(&Settings::aoPower, { .label = "AO Power", .format = "%.2f" });
			{
				const ui::Disabled noGI{ !_live.Draft().enableGI };
				field(&Settings::giStrength, { .label = "IL Source Brightness", .format = "%.2f" });
			}
			field(&Settings::aoRadius, { .label = "AO radius", .format = "%.1f units" });
			{
				const ui::Disabled noGI{ !_live.Draft().enableGI };
				field(&Settings::giRadius, { .label = "IL radius", .format = "%.1f units" });
			}
			if (showAdvanced)
				field(&Settings::minScreenRadius, { .label = "Min Screen Radius", .format = "%.3f" });
			// One schema array edited as two sliders.
			const Settings defaults = _live.DefaultSettings();
			const settings::Range fade{ 10000.0f, 50000.0f };
			edit.Apply(ui::EditSetting({ "DepthFadeNear", { .label = "Depth Fade Near", .help = "Where the effect starts to fade, in game units.", .format = "%.0f units" } },
				field.Values().depthFadeRange[0], defaults.depthFadeRange[0], fade));
			edit.Apply(ui::EditSetting({ "DepthFadeFar", { .label = "Depth Fade Far", .help = "Where the effect is gone, in game units.", .format = "%.0f units" } },
				field.Values().depthFadeRange[1], defaults.depthFadeRange[1], fade));
			if (showAdvanced)
				field(&Settings::thickness, { .label = "Thickness", .format = "%.1f units" });
		}
		if (const ui::Section section{ "ssgi-visual-il", { .title = "Visual - IL" } }; section) {
			const ui::Disabled off{ !IsSwitchedOn() || !_live.Draft().enableGI };
			if (showAdvanced)
				field(&Settings::giDistanceCompensation, { .label = "IL Distance Compensation", .format = "%.1f" });
			field(&Settings::giSaturation, { .label = "IL Saturation", .format = "%.1f%%", .scale = 100.0f });
		}
		if (const ui::Section section{ "ssgi-denoising", { .title = "Denoising" } }; section) {
			const ui::Disabled off{ !IsSwitchedOn() };
			field(&Settings::enableTemporalDenoiser, { .label = "Temporal Denoiser" });
			field(&Settings::enableBlur, { .label = "Blur" });
			if (showAdvanced) {
				{
					const ui::Disabled noTemporal{ !_live.Draft().enableTemporalDenoiser };
					field(&Settings::maxAccumFrames, { .label = "Max Frame Accumulation" });
				}
				{
					const ui::Disabled unused{ !_live.Draft().enableTemporalDenoiser && !_live.Draft().enableGI };
					field(&Settings::depthDisocclusion, { .label = "Movement Disocclusion", .format = "%.1f%%", .scale = 100.0f });
				}
				const ui::Disabled noBlur{ !_live.Draft().enableBlur };
				field(&Settings::blurRadius, { .label = "Blur Radius", .format = "%.1f px" });
				field(&Settings::distanceNormalisation, { .label = "Geometry Weight", .format = "%.2f" });
			}
		}
	}

	namespace
	{
		cs::AutoRegister<ScreenSpaceGI> _autoRegister;
	}
}
