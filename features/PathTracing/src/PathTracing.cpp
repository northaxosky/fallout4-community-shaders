#include "PathTracing.h"

#include <bit>
#include <stdexcept>
#include <utility>

#include "HairSpecular.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/Raytracing/ClientSettingsUI.h"
#include "Render/RenderHooks.h"
#include "Render/ScopedContextState.h"
#include "Skin.h"
#include "Utils/CSUtil.h"

namespace cs::features
{
	namespace cert = render::cert;
	namespace raytracing = render::raytracing;

	namespace
	{
		constexpr const wchar_t* kCompositePath = L"Data\\Shaders\\FO4\\PathTracing\\CompositeCS.hlsl";
		constexpr const wchar_t* kCopyDepthMVPath = L"Data\\Shaders\\FO4\\PathTracing\\CopyDepthMotionVectorsPS.hlsl";
		constexpr const wchar_t* kFullscreenVSPath = L"Data\\Shaders\\FO4\\FullscreenVS.hlsl";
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
		auto& runtime = raytracing::Runtime::Get();
		std::string error;
		if (!runtime.Load(error)) {
			FailLoad(std::move(error));
			return;
		}

		const bool hooked =
			cs::engine::RegisterPreDeferredPrePass(*this, [this] { OnPreDeferredPrePass(); }) &&
			// After the sky, before water, alpha and effects draw over the path traced scene and test against its
			// depth. Ahead of the other post-sky callbacks (Upscaling's pre-alpha capture).
			cs::engine::RegisterPostForwardSky(*this, [this] { OnPostForwardSky(); }, cs::engine::HookPriority::InnermostPost);
		if (!hooked) {
			FailLoad("Path Tracing needs the deferred prepass and forward sky render hooks.");
			return;
		}

		runtime.AddClient({
			.mode = Settings::kMode,
			.executePass = "PathTracing::Execute",
			.renderer = raytracing::ToCertRenderer(_settings),
			.wantsTrace = [this] { return WantsTrace(); },
			.prepareTrace = [this] { return _composite.EnsureTarget() &&
			                                engine::GetDepthStencilDSV(RE::BSGraphics::DepthStencilTargetID::kMain) &&
			                                engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kGBufferMotionVectors); },
			.buildSettings = [this] { return BuildSettings(); },
			.buildFeatureData = [this] { return BuildFeatureData(); },
		});
	}

	void PathTracing::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		_compositeCS = cs::util::RequireComputeShader("PathTracing/Composite.CS", kCompositePath);
		_fullscreenVS = cs::util::RequireShaderAs<ID3D11VertexShader>("PathTracing/Fullscreen.VS", kFullscreenVSPath);
		_copyDepthMVPS = cs::util::RequireShaderAs<ID3D11PixelShader>("PathTracing/CopyDepthMotionVectors.PS", kCopyDepthMVPath);

		D3D11_DEPTH_STENCIL_DESC depthDesc{};
		depthDesc.DepthEnable = TRUE;
		depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		depthDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;
		DX::ThrowIfFailed(a_device->CreateDepthStencilState(&depthDesc, _depthWriteState.put()));

		// Traced motion vectors replace the game's where a primary ray hit.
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

		_composite.Create(a_device);
		_passState = cs::render::CreateContextState(a_device);
		_shadersReady = true;
	}

	cert::Settings PathTracing::BuildSettings() const
	{
		const auto& s = _settings;
		auto settings = raytracing::ToCert(s);
		settings.water.absorptionScale = s.WaterAbsorptionScale;
		settings.advanced.diffuseBRDF = s.DiffuseBRDF;
		settings.advanced.hairBSDF = s.HairBSDF;
		settings.advanced.hairAzimuthalRoughness = s.HairAzimuthalRoughness;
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
		auto& restirDI = settings.restirDI;
		restirDI.enabled = s.ReSTIRDI;
		restirDI.maxHistoryLength = s.ReSTIRDIMaxHistory;
		restirDI.spatialNumSamples = s.ReSTIRDISpatialSamples;
		restirDI.spatialSamplingRadius = s.ReSTIRDISpatialRadius;
		restirDI.enableBoilingFilter = s.ReSTIRDIBoilingFilter;
		restirDI.boilingFilterStrength = s.ReSTIRDIBoilingFilterStrength;
		restirDI.discardInvisibleSamples = s.ReSTIRDIDiscardInvisible;
		auto& restirGI = settings.restirGI;
		restirGI.enabled = s.ReSTIRGI;
		restirGI.resamplingMode = s.ReSTIRGIResampling;
		restirGI.temporalBiasCorrection = s.ReSTIRGIBiasCorrection;
		restirGI.spatialBiasCorrection = s.ReSTIRGIBiasCorrection;
		restirGI.maxHistoryLength = s.ReSTIRGIMaxHistory;
		restirGI.maxReservoirAge = s.ReSTIRGIMaxAge;
		restirGI.spatialNumSamples = s.ReSTIRGISpatialSamples;
		restirGI.spatialSamplingRadius = s.ReSTIRGISpatialRadius;
		restirGI.enableBoilingFilter = s.ReSTIRGIBoilingFilter;
		restirGI.boilingFilterStrength = s.ReSTIRGIBoilingFilterStrength;
		restirGI.enableFinalVisibility = s.ReSTIRGIFinalVisibility;
		restirGI.enableFinalMIS = s.ReSTIRGIFinalMIS;
		settings.advanced.stablePlanes = s.StablePlanes;
		settings.experimental.pathTracingCull = s.PathTracingCull;
		settings.experimental.godrayShadows = s.Godrays == path_tracing::GodrayMode::kShadowed;
		return settings;
	}

	cert::FeatureData PathTracing::BuildFeatureData() const
	{
		// Zeroed like CERT's own copy; its Fallout 4 materials read only the hair and skin blocks.
		cert::FeatureData data{};
		// CERT: roughness = 1 - saturate(glossiness * 0.01), albedo = saturate(albedo * baseColorMult).
		if (const auto* hair = HairSpecular::GetSingleton(); hair->IsActive() && hair->IsEnabled())
			data.hairSpecular = std::bit_cast<cert::FeatureData::HairSpecularSettings>(hair->GetSharedSettings());
		if (const auto* skin = Skin::GetSingleton(); skin->IsActive() && skin->IsEnabled())
			data.skin = std::bit_cast<cert::FeatureData::SkinData>(skin->GetSharedSettings());
		return data;
	}

	void PathTracing::OnEnabledChanged(bool) noexcept
	{
		raytracing::Runtime::Get().MarkSettingsDirty();
	}

	void PathTracing::OnPreDeferredPrePass()
	{
		_worldFrame = false;
		auto& runtime = raytracing::Runtime::Get();
		if (!runtime.IsServing(cert::Mode::kPathTracing) || !IsEnabled())
			return;
		// Raster culling also removes the godray shadow cascades.
		const bool rasterCulled = _settings.PathTracingCull != cert::PTCullMode::kDisabled;
		if (rasterCulled && _settings.Godrays == path_tracing::GodrayMode::kDisabled)
			cs::engine::DisableGodraysThisFrame();

		if (!runtime.Trace())
			return;

		// NVGodrays needs depth before the post-sky copy.
		if (rasterCulled && _settings.Godrays != path_tracing::GodrayMode::kDisabled) {
			_composite.UpdateConstants(runtime.Context());
			CopyDepthAndMotionVectors(runtime.Context(), false);
		}
		_worldFrame = true;
	}

	void PathTracing::OnPostForwardSky()
	{
		auto& runtime = raytracing::Runtime::Get();
		if (!_worldFrame || !runtime.IsServing(cert::Mode::kPathTracing) || !IsEnabled())
			return;
		_worldFrame = false;
		auto* context = runtime.Context();
		_composite.UpdateConstants(context);
		_composite.Run(context, _compositeCS.get(), runtime.Main(), runtime.Depth());
		CopyDepthAndMotionVectors(context);
	}

	void PathTracing::CopyDepthAndMotionVectors(ID3D11DeviceContext* a_context, bool a_motionVectors)
	{
		auto* motionRTV = a_motionVectors ? engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kGBufferMotionVectors) : nullptr;
		auto* depthDSV = cs::engine::GetDepthStencilDSV(RE::BSGraphics::DepthStencilTargetID::kMain);
		if (!depthDSV || (a_motionVectors && !motionRTV))
			throw std::runtime_error("path tracing depth or motion target unavailable");
		const auto& runtime = raytracing::Runtime::Get();
		cs::render::annotation::ScopedEvent event(a_motionVectors ? "PathTracing::CopyDepthMotionVectors" : "PathTracing::CopyDepth");
		cs::render::ScopedContextState scope(a_context, _passState.get());
		D3D11_VIEWPORT viewport{};
		viewport.Width = static_cast<float>(runtime.Width());
		viewport.Height = static_cast<float>(runtime.Height());
		viewport.MaxDepth = 1.0f;
		a_context->RSSetViewports(1, &viewport);
		a_context->RSSetState(_rasterizerState.get());
		a_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		a_context->OMSetRenderTargets(motionRTV ? 1 : 0, motionRTV ? &motionRTV : nullptr, depthDSV);
		a_context->OMSetDepthStencilState(_depthWriteState.get(), 0);
		a_context->OMSetBlendState(_motionBlendState.get(), nullptr, 0xFFFFFFFF);
		a_context->VSSetShader(_fullscreenVS.get(), nullptr, 0);
		a_context->PSSetShader(_copyDepthMVPS.get(), nullptr, 0);
		ID3D11ShaderResourceView* srvs[] = { runtime.Depth(), runtime.MotionVectors(), runtime.Main() };
		a_context->PSSetShaderResources(0, static_cast<UINT>(std::size(srvs)), srvs);
		auto* buffer = _composite.Constants();
		a_context->PSSetConstantBuffers(0, 1, &buffer);
		a_context->Draw(3, 0);
	}

	void PathTracing::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		const raytracing::ClientSettingsUI shared{ field };
		shared.DrawStatus();
		if (const ui::Section section{ "path-tracing-general", { .title = "General" } }; section)
			shared.DrawGeneral();
		shared.DrawNRD();
		shared.DrawLighting();
		if (const ui::Section section{ "path-tracing-material", { .title = "Material" } }; section) {
			shared.DrawMaterial();
			field.Choice(&Settings::DiffuseBRDF);
		}
		const auto& draft = _live.Draft();
		if (const ui::Section section{ "path-tracing-restir-di", { .title = "ReSTIR DI" } }; section) {
			field(&Settings::ReSTIRDI);
			if (draft.ReSTIRDI) {
				field(&Settings::ReSTIRDIMaxHistory);
				field(&Settings::ReSTIRDISpatialSamples);
				field(&Settings::ReSTIRDISpatialRadius, { .format = "%.0f" });
				field(&Settings::ReSTIRDIBoilingFilter);
				if (draft.ReSTIRDIBoilingFilter)
					field(&Settings::ReSTIRDIBoilingFilterStrength, { .format = "%.2f" });
				field(&Settings::ReSTIRDIDiscardInvisible);
			}
		}
		if (const ui::Section section{ "path-tracing-restir-gi", { .title = "ReSTIR GI" } }; section) {
			field(&Settings::ReSTIRGI);
			if (draft.ReSTIRGI) {
				field.Choice(&Settings::ReSTIRGIResampling);
				const auto mode = draft.ReSTIRGIResampling;
				const bool fused = mode == cert::ReSTIRGIResamplingMode::kFusedSpatiotemporal;
				const bool both = fused || mode == cert::ReSTIRGIResamplingMode::kTemporalAndSpatial;
				const bool temporal = both || mode == cert::ReSTIRGIResamplingMode::kTemporal;
				const bool spatial = both || mode == cert::ReSTIRGIResamplingMode::kSpatial;
				if (temporal || spatial)
					field.Choice(&Settings::ReSTIRGIBiasCorrection);
				if (temporal) {
					field(&Settings::ReSTIRGIMaxHistory);
					field(&Settings::ReSTIRGIMaxAge);
				}
				if (spatial) {
					field(&Settings::ReSTIRGISpatialSamples);
					field(&Settings::ReSTIRGISpatialRadius, { .format = "%.0f" });
				}
				field(&Settings::ReSTIRGIBoilingFilter);
				if (draft.ReSTIRGIBoilingFilter)
					field(&Settings::ReSTIRGIBoilingFilterStrength, { .format = "%.2f" });
				field(&Settings::ReSTIRGIFinalVisibility);
				field(&Settings::ReSTIRGIFinalMIS);
			}
		}
		shared.DrawSHaRC();
		if (const ui::Section section{ "path-tracing-sss", { .title = "Subsurface Scattering" } }; section) {
			field(&Settings::SubsurfaceScattering);
			if (draft.SubsurfaceScattering) {
				field(&Settings::SSSSampleCount);
				field(&Settings::SSSMaxSampleRadius, { .format = "%.2f" });
				field(&Settings::SSSTransmission);
				field(&Settings::SSSMaterialOverride);
				if (draft.SSSMaterialOverride) {
					field(&Settings::SSSTransmissionColor);
					field(&Settings::SSSScatteringColor);
					field(&Settings::SSSScale, { .format = "%.2f" });
					field(&Settings::SSSAnisotropy, { .format = "%.2f" });
				}
			}
		}
		if (const ui::Section section{ "path-tracing-hair", { .title = "Hair" } }; section) {
			field.Choice(&Settings::HairBSDF);
			if (draft.HairBSDF == cert::HairBSDF::kChiangBSDF)
				field(&Settings::HairAzimuthalRoughness, { .format = "%.2f" });
		}
		if (const ui::Section section{ "path-tracing-advanced", { .title = "Advanced" } }; section) {
			field(&Settings::StablePlanes);
			field(&Settings::WaterAbsorptionScale, { .format = "%.2f" });
			shared.DrawBackend();
			field.Choice(&Settings::PathTracingCull);
			if (draft.PathTracingCull != cert::PTCullMode::kDisabled)
				field.Choice(&Settings::Godrays);
		}
	}

	void PathTracing::DrawDebug()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		raytracing::ClientSettingsUI{ field }.DrawDiagnostics();
	}

	static AutoRegister<PathTracing> _autoRegister;
}
