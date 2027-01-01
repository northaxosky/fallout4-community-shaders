#include "SubsurfaceScattering.h"

#include <algorithm>
#include <cmath>
#include <span>

#include "Log.h"
#include "LogThrottle.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/ComputePasses.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBindings.h"
#include "Render/FrameProfiler.h"
#include "Render/GBufferViews.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/PrepassLane.h"
#include "Render/PrepassTechnique.h"
#include "Render/RenderExtents.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Render/TemporalRenderer.h"
#include "SkinProfile.h"
#include "SubsurfaceScatteringKernel.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.subsurfacescattering");
		using RT = RE::BSGraphics::RenderTargetID;
		using cs::render::ComputePasses;
		using cs::render::CreateComputeTexture;
		namespace sss = subsurface_scattering;

		struct alignas(16) LayersCB
		{
			render::SkinLayers skin;
			float projectionX, projectionY;
		};
		static_assert(sizeof(LayersCB) == 48 && offsetof(LayersCB, projectionX) == 40);

		// Burley and the vertical pass read the target they write.
		bool SupportsTypedUAV(ID3D11Device* a_device, DXGI_FORMAT a_format)
		{
			D3D11_FEATURE_DATA_FORMAT_SUPPORT2 support{ a_format, 0 };
			constexpr UINT required = D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD | D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE;
			return a_device && SUCCEEDED(a_device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, &support, sizeof(support))) &&
			       (support.OutFormatSupport2 & required) == required;
		}
	}

	SubsurfaceScattering* SubsurfaceScattering::GetSingleton()
	{
		static SubsurfaceScattering instance;
		return &instance;
	}

	void SubsurfaceScattering::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [](cs::engine::ShaderReplacementRegistration& a_registration) {
				if (a_registration.targetId == cs::engine::ShaderInjectionTarget::kBsdfComposite)
					a_registration.bind = &cs::engine::BindGBufferViews;
			})) {
			FailLoad("Subsurface Scattering shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPrepassAuxChannel(*this, cs::engine::PrepassAuxChannel::kHumanSkin, [this] { return CanRun(); }) ||
			!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassDrawFlag::kHumanSkin, &sss::IsHumanSkinDraw)) {
			FailLoad("Subsurface Scattering skin profile registration failed.");
			return;
		}
		if (!cs::engine::RegisterPreDeferredLightsImpl(*this, [] { GetSingleton()->ApplyNativeControls(); }) ||
			!cs::engine::RegisterPreDeferredComposite(*this, [] { GetSingleton()->OnPreDeferredComposite(); }) ||
			!cs::engine::RegisterPreSecondDeferredComposite(*this, [] { GetSingleton()->OnPreSecondDeferredComposite(); })) {
			FailLoad("Subsurface Scattering render hooks could not register.");
			return;
		}
		if (!cs::engine::RegisterPostLightingRenderPasses(*this, &OnLightingRenderPasses)) {
			FailLoad("Subsurface Scattering skin bounds hook could not register.");
			return;
		}
	}

	void SubsurfaceScattering::OnDataLoaded()
	{
		sss::ResolveBaseRaceKeywords();
	}

	bool SubsurfaceScattering::CompileShaders()
	{
		constexpr auto extract = L"Data\\Shaders\\SubsurfaceScattering\\DiffuseExtractionCS.hlsl";
		constexpr auto separable = L"Data\\Shaders\\SubsurfaceScattering\\SeparableSSSCS.hlsl";
		_diffusion = cs::util::CompileComputeShader("SubsurfaceScattering/Layers.CS", L"Data\\Shaders\\FO4\\SubsurfaceScattering\\LayersCS.hlsl");
		_prepare = cs::util::CompileComputeShader("SubsurfaceScattering/Prepare.CS", L"Data\\Shaders\\FO4\\SubsurfaceScattering\\PrepareCS.hlsl");
		_extract = cs::util::CompileComputeShader("SubsurfaceScattering/DiffuseExtraction.CS", extract);
		_extractBurley = cs::util::CompileComputeShader("SubsurfaceScattering/DiffuseExtractionBurley.CS", extract, { { "BURLEY", "" } });
		_horizontal = cs::util::CompileComputeShader("SubsurfaceScattering/HorizontalBlur.CS", separable, { { "HORIZONTAL", "" } });
		_vertical = cs::util::CompileComputeShader("SubsurfaceScattering/VerticalBlur.CS", separable);
		_burley = cs::util::CompileComputeShader("SubsurfaceScattering/Burley.CS", separable, { { "BURLEY", "" } });
		const bool ready = static_cast<bool>(_prepare) && static_cast<bool>(_extract) && static_cast<bool>(_extractBurley) && static_cast<bool>(_horizontal) && static_cast<bool>(_vertical) && static_cast<bool>(_burley);
		return ready;
	}

	void SubsurfaceScattering::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		try {
			_constants = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc<sss::Constants>());
			_consumer = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc<ConsumerCB>());
			_layers = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc<LayersCB>());
			_layers->SetName("SubsurfaceScattering/Layers.Buffer");
			_consumerData.reset();
			_constants->SetName("SubsurfaceScattering/Constants.Buffer");
			_consumer->SetName("SubsurfaceScattering/Consumer.Buffer");
			_failed = !CompileShaders();
		} catch (const std::exception& e) {
			_failed = true;
			L->error("Subsurface Scattering initialization failed: {}", e.what());
		}
	}

	bool SubsurfaceScattering::EnsureResources(ID3D11Texture2D* a_target)
	{
		D3D11_TEXTURE2D_DESC target{};
		a_target->GetDesc(&target);
		if (_resourcesReady && target.Width == _textures.width && target.Height == _textures.height && target.Format == _textures.format)
			return true;
		_resourcesReady = false;
		if (!SupportsTypedUAV(cs::engine::GetDevice(), target.Format)) {
			_unsupported = true;
			L->error("Subsurface Scattering is unavailable: the device lacks typed UAV loads for DXGI format {}.", static_cast<int>(target.Format));
			return false;
		}
		try {
			Resources resources;
			resources.width = target.Width;
			resources.height = target.Height;
			resources.format = target.Format;
			resources.mask = CreateComputeTexture(target.Width, target.Height, DXGI_FORMAT_R8G8_UNORM, "SubsurfaceScattering/Mask");
			resources.normal = CreateComputeTexture(target.Width, target.Height, DXGI_FORMAT_R16G16_FLOAT, "SubsurfaceScattering/Normal");
			resources.albedo = CreateComputeTexture(target.Width, target.Height, DXGI_FORMAT_R16G16B16A16_FLOAT, "SubsurfaceScattering/Albedo");
			resources.diffuseNoAlbedo = CreateComputeTexture(target.Width, target.Height, target.Format, "SubsurfaceScattering/DiffuseNoAlbedo");
			resources.horizontal = CreateComputeTexture(target.Width, target.Height, target.Format, "SubsurfaceScattering/BlurHorizontalTemp");
			_textures = std::move(resources);
			_resourcesReady = true;
			return true;
		} catch (const std::exception& e) {
			_failed = true;
			L->error("Subsurface Scattering resource creation failed: {}", e.what());
			return false;
		}
	}

	void SubsurfaceScattering::UpdateKernels()
	{
		const auto& s = _settings;
		const std::array<float, 12> key{
			s.baseProfileStrength[0], s.baseProfileStrength[1], s.baseProfileStrength[2],
			s.baseProfileFalloff[0], s.baseProfileFalloff[1], s.baseProfileFalloff[2],
			s.humanProfileStrength[0], s.humanProfileStrength[1], s.humanProfileStrength[2],
			s.humanProfileFalloff[0], s.humanProfileFalloff[1], s.humanProfileFalloff[2]
		};
		if (_kernelsBuilt && key == _kernelKey)
			return;
		const std::span kernels{ _data.Kernels };
		sss::CalculateKernel(s.baseProfileStrength, s.baseProfileFalloff, kernels.first<sss::kKernelSamples>());
		sss::CalculateKernel(s.humanProfileStrength, s.humanProfileFalloff, kernels.last<sss::kKernelSamples>());
		_kernelKey = key;
		_kernelsBuilt = true;
	}

	void SubsurfaceScattering::UpdateConstants(const cs::engine::WorldCameraRecord& a_camera, const cs::render::PixelRect& a_rect)
	{
		const auto& s = _settings;
		UpdateKernels();
		// FO4: row-vector projections keep upstream's m[0][0] at _11.
		_data.SSSS_FOVY = std::atan(1.0f / a_camera.Projection._11) * 2.0f * (180.0f / 3.14159265359f);
		_data.BaseProfile = { s.baseProfileBlurRadius, s.baseProfileThickness, 0, 0 };
		_data.HumanProfile = { s.humanProfileBlurRadius, s.humanProfileThickness, 0, 0 };
		_data.BurleySamples = s.burleySamples;
		// Burley always removes and reapplies the full albedo.
		_data.ScatterMode = !Lighting().skin.value_or(false) && s.ssMode == sss::kSeparable ?
		                        static_cast<std::uint32_t>(std::clamp(s.scatterMode, static_cast<int>(sss::kPreScatter), static_cast<int>(sss::kPreAndPostScatter))) :
		                        static_cast<std::uint32_t>(sss::kPostScatter);
		_data.MeanFreePathBase = { s.meanFreePathBase[0], s.meanFreePathBase[1], s.meanFreePathBase[2], s.meanFreePathBase[3] };
		_data.MeanFreePathHuman = { s.meanFreePathHuman[0], s.meanFreePathHuman[1], s.meanFreePathHuman[2], s.meanFreePathHuman[3] };
		_data.DispatchOrigin = { a_rect.x0, a_rect.y0 };
		_constants->Update(_data);
	}

	void SubsurfaceScattering::ApplyNativeControls()
	{
		const auto controls = cs::engine::GetNativeSubsurfaceControls();
		if (!controls)
			return;
		// A feature that cannot dispatch must leave the native pipeline stock.
		if (!CanRun()) {
			RestoreNativeControls();
			return;
		}
		if (!_native)
			_native = NativeSnapshot{ controls->screenSpaceSubsurfaceScatteringEnabled, controls->characterLightEnabled,
				controls->characterLightParams.r, controls->characterLightParams.g };
		// FO4: the t15 hook needs the native flag, which adds a second composite pass.
		controls->screenSpaceSubsurfaceScatteringEnabled = SkinDrawnThisFrame();
		controls->characterLightEnabled = _settings.enableCharacterLighting;
		if (_settings.enableCharacterLighting) {
			// FO4: DFLight reads only the rim (x) and fill (y) character light lanes.
			controls->characterLightParams.r = _native->rim * _settings.characterLightingStrength;
			controls->characterLightParams.g = _native->fill * _settings.characterLightingStrength;
		}
		_nativeApplied = true;
	}

	void SubsurfaceScattering::RestoreNativeControls() noexcept
	{
		const auto controls = cs::engine::GetNativeSubsurfaceControls();
		if (controls && _native) {
			controls->screenSpaceSubsurfaceScatteringEnabled = _native->screenSpaceSubsurfaceScattering;
			controls->characterLightEnabled = _native->characterLight;
			controls->characterLightParams.r = _native->rim;
			controls->characterLightParams.g = _native->fill;
		}
		_native.reset();
		_nativeApplied = false;
	}

	void SubsurfaceScattering::UpdateConsumer(bool a_produced)
	{
		// Forcing the native flag on must not blur skin the user's INI left unblurred.
		const ConsumerCB data{ .Produced = a_produced, .NativeDisabled = _native && !_native->screenSpaceSubsurfaceScattering };
		if (_consumerData == data)
			return;
		_consumer->Update(data);
		_consumerData = data;
	}

	void SubsurfaceScattering::OnLightingRenderPasses(const cs::engine::LightingRenderPassesCall& a_call, const RE::BSShaderProperty::RenderPassArray* a_passes) noexcept
	{
		namespace pt = cs::engine::prepass_technique;
		auto* self = GetSingleton();
		const auto* accumulator = a_call.accumulator;
		if (!a_passes || !a_call.geometry || !accumulator || accumulator->renderMode != RE::BSShaderManager::etRenderMode::kDeferredGBuffer || !self->CanCollectBounds())
			return;
		static const auto prepassVtable = REL::Relocation<std::uintptr_t>{ RE::VTABLE::BSDFPrePassShader[0] }.address();
		// FO4: skin replays from command buffers; bound it from the pass list.
		bool skin = false;
		for (const auto* pass = a_passes->passList; pass && !skin; pass = pass->propertyNext)
			skin = pass->passEnum != UINT32_MAX && (pass->passEnum & (pt::kSkinTint | pt::kFace)) && pass->shader &&
			       *reinterpret_cast<const std::uintptr_t*>(pass->shader) == prepassVtable;
		if (!skin)
			return;
		self->_skinFrame.store(cs::engine::GetFrameCount(), std::memory_order_relaxed);
		// FO4: Prepare masks out first-person skin, so it never needs a dispatch.
		if (accumulator->firstPerson || !cs::engine::IsWorldAccumulator(accumulator))
			return;
		const auto& bound = a_call.geometry->worldBound;
		// A fixed, empty or non-finite bound may miss the skin; go full screen.
		if (a_call.geometry->HasFlag(RE::NiAVObject::Flag::kFixedWorldBound) || !(bound.fRadius > 0.0f) || !std::isfinite(bound.fRadius + bound.center.x + bound.center.y + bound.center.z))
			self->_skinFullScreen.store(true, std::memory_order_relaxed);
		const auto index = self->_skinBoundCount.fetch_add(1, std::memory_order_relaxed);
		if (index < kMaxSkinBounds)
			self->_skinBounds[index] = { { bound.center.x, bound.center.y, bound.center.z }, bound.fRadius };
	}

	render::PixelRect SubsurfaceScattering::ResolveSkinRect()
	{
		// Overflow keeps counting, so a full buffer widens to the whole frame.
		const auto count = _skinBoundCount.exchange(0, std::memory_order_relaxed);
		const bool fullScreen = _skinFullScreen.exchange(false, std::memory_order_relaxed);
		if (!count)
			return {};
		const auto extent = cs::render::GetRenderResolution().render;
		const auto full = cs::render::PixelRect::Full(extent);
		const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
		if (!camera || !extent.IsValid() || count > kMaxSkinBounds || fullScreen)
			return full;
		// Separable taps reach 6 blur radii in world units past the skin.
		const float reach = _settings.ssMode == sss::kSeparable ? 6.0f * (std::max)(_settings.baseProfileBlurRadius, _settings.humanProfileBlurRadius) : 0.0f;
		cs::render::PixelRect rect;
		for (std::uint32_t i = 0; i < count; ++i) {
			const auto& bound = _skinBounds[i];
			const auto projected = cs::engine::ProjectSphereToPixelRect(*camera, bound.center, bound.radius + reach, extent);
			if (!projected)
				return full;
			rect.Union(*projected);
		}
		return rect;
	}

	void SubsurfaceScattering::OnPreDeferredComposite()
	{
		_produced = false;
		_skinRect = ResolveSkinRect();
		_skinRectPixels.store(_skinRect.Width() * _skinRect.Height(), std::memory_order_relaxed);
		auto* context = cs::engine::GetImmediateContext();
		if (!context || !_consumer)
			return;
		// Every frame starts on the stock blur; the dispatch opts out of it.
		UpdateConsumer(false);
		auto* cb = _consumer->CB();
		cs::engine::BindFrameConstantBuffers(context, cs::engine::ShaderStage::kPixel, cs::render::kSssConsumerSlot.first, 1, &cb);
	}

	void SubsurfaceScattering::OnPreSecondDeferredComposite()
	{
		auto* context = cs::engine::GetImmediateContext();
		if (!CanRun() || !context || !_consumer ||
			!_prepare || !_extract || !_extractBurley || !_horizontal || !_vertical || !_burley)
			return;
		// Upstream dispatches only on frames that drew skin.
		if (_skinRect.IsEmpty()) {
			_skippedFrames.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
		auto* depth = cs::render::GetCanonicalSceneDepthSRV();
		// FO4: raw depth marks first-person pixels, which canonical depth cannot.
		auto* rawDepth = cs::engine::GetSceneDepthSRV();
		auto* normals = cs::engine::GetRenderTargetSRV(RT::kGBufferNormal);
		// FO4: GBufferAmbient carries the material class in its alpha.
		auto* material = cs::engine::GetRenderTargetSRV(RT::kGBufferAmbient);
		auto* albedo = cs::engine::GetRenderTargetSRV(RT::kGBufferAlbedoSpecular);
		auto* profile = cs::engine::GetPrepassAuxSRV(cs::engine::PrepassAuxChannel::kHumanSkin);
		auto* diffuse = cs::engine::GetRenderTargetSRV(RT::kDiffuseLight);
		auto* diffuseTiled = cs::engine::GetRenderTargetSRV(RT::kDiffuseLightTiled);
		auto* color = cs::engine::GetRenderTargetSRV(RT::kMainCopy);
		auto* colorUAV = cs::engine::GetRenderTargetUAV(RT::kMainCopy);
		auto* colorTexture = cs::engine::GetRenderTargetTexture(RT::kMainCopy);
		if (!camera || !depth || !rawDepth || !normals || !material || !albedo || !profile || !diffuse || !color || !colorUAV || !colorTexture ||
			!cs::render::IsSharedDataReady() || !EnsureResources(colorTexture))
			return;
		auto& t = _textures;
		const UINT width = _skinRect.Width();
		const UINT height = _skinRect.Height();
		try {
			UpdateConstants(*camera, _skinRect);
			// FO4: the main copy is the second composite's t10; blur it in place.
			cs::engine::ComputeOMScope scope(context, 8, 2, 6, 2);
			cs::render::ScopedComputeSharedDataBinding substrate(context);
			auto* sampler = cs::render::GetPointClampSampler();
			context->CSSetSamplers(0, 1, &sampler);
			auto* constants = _constants->CB();
			context->CSSetConstantBuffers(cs::render::kSssConstantsSlot.first, 1, &constants);
			// Null without SSGI, which reads as disabled.
			winrt::com_ptr<ID3D11Buffer> ssgi;
			cs::engine::GetStageBindings(context, cs::engine::ShaderStage::kPixel, cs::render::kSsgiConsumerSlot.first, 1, ssgi.put());
			ComputePasses pass(context, cs::render::kSsgiConsumerSlot.first, ssgi.get());
			cs::render::annotation::ScopedEvent dispatch("SubsurfaceScattering::Dispatch", false);
			const bool layered = Lighting().skin.value_or(false);
			if (layered) {
				_layers->Update(LayersCB{ Lighting().layers, camera->Projection._11, camera->Projection._22 });
				auto* buffer = _layers->CB();
				context->CSSetConstantBuffers(render::kSssLayersSlot.first, 1, &buffer);
			}
			const bool separable = !layered && _settings.ssMode == sss::kSeparable;
			// Separable reads albedo off skin; Prepare writes it only under the mask.
			auto* scatterAlbedo = separable ? albedo : t.albedo->srv.get();
			const auto scatter = [&](ID3D11ComputeShader* a_shader, ID3D11ShaderResourceView* a_input,
									 ID3D11UnorderedAccessView* a_output, const char* a_name) {
				pass.Run(a_shader, { a_input, depth, t.mask->srv.get(), scatterAlbedo, t.normal->srv.get() },
					{ a_output }, width, height, 8, a_name);
			};
			// The passes below touch only the rect; the mask must read zero beyond it.
			constexpr float kClear[4]{};
			context->ClearUnorderedAccessViewFloat(t.mask->uav.get(), kClear);
			// Keeps the preview free of stale texels beyond the rect.
			if (SelectedPreview() == Preview::kDiffuse)
				context->ClearUnorderedAccessViewFloat(t.diffuseNoAlbedo->uav.get(), kClear);
			pass.Run(_prepare.get(), { normals, material, albedo, rawDepth, profile, diffuse, diffuseTiled },
				{ t.mask->uav.get(), t.normal->uav.get(), t.albedo->uav.get(), colorUAV }, width, height, 8, "SubsurfaceScattering::Prepare");
			pass.Run(separable ? _extract.get() : _extractBurley.get(), { color, nullptr, separable ? nullptr : t.mask->srv.get(), scatterAlbedo },
				{ t.diffuseNoAlbedo->uav.get() }, width, height, 8, "SubsurfaceScattering::DiffuseExtraction");
			if (layered) {
				scatter(_diffusion.get(), t.diffuseNoAlbedo->srv.get(), colorUAV, "SubsurfaceScattering::Layers");
			} else if (separable) {
				scatter(_horizontal.get(), t.diffuseNoAlbedo->srv.get(), t.horizontal->uav.get(), "SubsurfaceScattering::HorizontalBlur");
				scatter(_vertical.get(), t.horizontal->srv.get(), colorUAV, "SubsurfaceScattering::VerticalBlur");
			} else {
				scatter(_burley.get(), t.diffuseNoAlbedo->srv.get(), colorUAV, "SubsurfaceScattering::Burley");
			}
			_lastMode = layered ? 2 : static_cast<std::uint8_t>(_settings.ssMode);
		} catch (const std::exception& e) {
			CS_LOG_EVERY_MS(L, 2000, spdlog::level::err, "Subsurface Scattering dispatch failed: {}", e.what());
			return;
		}
		// UAV write unbound the main copy behind engine t10/t3 shadow state.
		cs::engine::ResubmitPixelShaderResource(color);
		// The second composite's proxy copy predates this write.
		cs::render::TemporalRenderer::GetSingleton()->InvalidateProxy(RT::kMainCopy);
		++_dispatches;
		_produced = true;
		UpdateConsumer(true);
	}

	std::span<const FeatureDebugView> SubsurfaceScattering::GetDebugViews() const noexcept
	{
		static constexpr std::array views{
			FeatureDebugView{ .id = "mask", .label = "Skin mask", .kind = FeatureDebugViewKind::kTexturePreview, .textureProvider = [](const Feature& a_feature) {
								 return static_cast<const SubsurfaceScattering&>(a_feature).GetDebugTexture(Preview::kMask);
							 } },
			FeatureDebugView{ .id = "diffuse", .label = "Diffuse without albedo", .kind = FeatureDebugViewKind::kTexturePreview, .textureProvider = [](const Feature& a_feature) {
								 return static_cast<const SubsurfaceScattering&>(a_feature).GetDebugTexture(Preview::kDiffuse);
							 } }
		};
		return views;
	}

	FeatureDebugTexture SubsurfaceScattering::GetDebugTexture(Preview a_view) const
	{
		FeatureDebugTexture result{ .unavailableText = "Buffer not allocated." };
		if (SelectedPreview() == a_view && _resourcesReady) {
			result.texture = (a_view == Preview::kMask ? _textures.mask : _textures.diffuseNoAlbedo)->srv.get();
			result.width = _textures.width;
			result.height = _textures.height;
		}
		return result;
	}

	void SubsurfaceScattering::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink.Field("resources_ready", _resourcesReady.load()).Field("resource_init_failed", _failed.load()).Field("typed_uav_unsupported", _unsupported.load()).Field("produced", _produced.load()).Field("dispatches", static_cast<std::int64_t>(_dispatches.load())).Field("skin_drawn", SkinDrawnThisFrame()).Field("world_skin_drawn", _skinRectPixels.load(std::memory_order_relaxed) != 0).Field("skin_rect_pixels", static_cast<std::int64_t>(_skinRectPixels.load(std::memory_order_relaxed))).Field("skipped_frames", static_cast<std::int64_t>(_skippedFrames.load(std::memory_order_relaxed))).Field("mode", _lastMode.load() == 2 ? "layers" : _lastMode.load() == sss::kSeparable ? "separable" :
																																																																																																																																																																								   "burley")
			.Field("native_controls_applied", _nativeApplied.load())
			.Dimensions("working", _textures.width, _textures.height);
		cs::render::profiling::CollectPassTimings(a_sink, *this);
	}

	void SubsurfaceScattering::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		// The mean free path member splits into a color and a distance field.
		const auto meanFreePath = [&](settings::Color4 Settings::* a_member) {
			auto& value = field.Values().*a_member;
			const Settings defaultSettings = _live.DefaultSettings();
			const auto& defaults = defaultSettings.*a_member;
			const std::string key(sss::kSchema.Find(a_member).key);
			settings::Float3 color{ value[0], value[1], value[2] };
			const settings::Float3 defaultColor{ defaults[0], defaults[1], defaults[2] };
			if (edit.Apply(ui::EditSetting({ key + "-color", { .label = "Mean Free Path Color", .help = "How far red, green and blue light travel under the skin." } }, color, defaultColor)))
				std::ranges::copy(color, value.begin());
			edit.Apply(ui::EditSetting({ key + "-distance", { .label = "Mean Free Path Distance", .help = "How far light travels under the skin.", .format = "%.2f" } },
				value[3], defaults[3], settings::Range{ 0.01f, 10.0f }));
		};
		if (_unsupported)
			ui::Text("Unavailable: this GPU lacks typed UAV loads for the main color format.", { .wrap = true });
		if (const ui::Section section{ "sss-method", { .title = "Method" } }; section) {
			static const std::array modes{
				ui::Option<int>{ sss::kSeparable, "Separable SSS" },
				ui::Option<int>{ sss::kBurley, "Burley" }
			};
			field.Choice(&Settings::ssMode, modes, { .label = "Mode" });
			if (_live.Draft().ssMode == sss::kSeparable) {
				static const std::array scatter{
					ui::Option<int>{ sss::kPreScatter, "Pre-scatter" },
					ui::Option<int>{ sss::kPostScatter, "Post-scatter" },
					ui::Option<int>{ sss::kPreAndPostScatter, "Pre and Post" }
				};
				field.Choice(&Settings::scatterMode, scatter, { .label = "Albedo Handling" });
			} else {
				field(&Settings::burleySamples, { .label = "Burley Samples" });
			}
		}
		if (_live.Draft().ssMode == sss::kSeparable) {
			if (const ui::Section section{ "sss-base-profile", { .title = "Base Profile" } }; section) {
				field(&Settings::baseProfileBlurRadius, { .label = "Blur Radius", .format = "%.2f" });
				field(&Settings::baseProfileThickness, { .label = "Thickness", .format = "%.2f" });
				field(&Settings::baseProfileStrength, { .label = "Strength" });
				field(&Settings::baseProfileFalloff, { .label = "Falloff" });
			}
			if (const ui::Section section{ "sss-human-profile", { .title = "Human Profile" } }; section) {
				field(&Settings::humanProfileBlurRadius, { .label = "Blur Radius", .format = "%.2f" });
				field(&Settings::humanProfileThickness, { .label = "Thickness", .format = "%.2f" });
				field(&Settings::humanProfileStrength, { .label = "Strength" });
				field(&Settings::humanProfileFalloff, { .label = "Falloff" });
			}
		} else {
			if (const ui::Section section{ "sss-base-profile", { .title = "Base Profile" } }; section)
				meanFreePath(&Settings::meanFreePathBase);
			if (const ui::Section section{ "sss-human-profile", { .title = "Human Profile" } }; section)
				meanFreePath(&Settings::meanFreePathHuman);
		}
		if (const ui::Section section{ "sss-character-light", { .title = "Character Light" } }; section) {
			field(&Settings::enableCharacterLighting, { .label = "Enable Character Lighting" });
			if (_live.Draft().enableCharacterLighting)
				field(&Settings::characterLightingStrength, { .label = "Strength", .format = "%.2f" });
		}
	}

	namespace
	{
		cs::AutoRegister<SubsurfaceScattering> _autoRegister;
	}
}
