#include "TruePBR.h"

#include "DecalHooks.h"
#include "ForwardDraws.h"
#include "LoadNotices.h"
#include "MaterialLoadHooks.h"
#include "MaterialRegistry.h"
#include "MaterialTagHooks.h"
#include "MaterialTags.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "Menu/SettingsEdit.h"
#include "PrepassClassifier.h"
#include "Render/Annotation.h"
#include "Render/ComputePasses.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/GBufferViews.h"
#include "Render/PrepassLane.h"
#include "Render/RenderHooks.h"
#include "Render/RenderTargetFormats.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "TextureSetHooks.h"
#include "Utils/CSUtil.h"
#include "World/EditorIDs.h"

#include <DearModdingUI/Client.h>

#include <array>
#include <format>

namespace cs::features
{
	TruePBR* TruePBR::GetSingleton()
	{
		static TruePBR instance;
		return &instance;
	}

	namespace
	{
		// HLSL TruePBRDecalDraw in FO4/TruePBR/Decal.hlsli.
		struct DecalLaneCB
		{
			std::uint32_t lane[4];
		};

		// Glints2023.hlsli's CustomRand4Texture wraps at this size.
		constexpr UINT kGlintNoiseSize = 128;

		constexpr std::uint8_t kRgbMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
		constexpr std::uint8_t kRgbaMask = D3D11_COLOR_WRITE_ENABLE_ALL;

		constexpr std::array kDebugViews{
			FeatureDebugView{ "classified", "Classified draws", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "record", "Material record (color per id)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "base_color", "Base color (after metal)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "roughness", "Roughness", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "metallic_f0", "F0 (metals carry their color)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "ambient_occlusion", "Material ambient occlusion", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "parallax_offset", "Parallax offset (uv x5 + 0.5 in RG, shadow in B)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "features0", "Feature map 0 (coat color)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "features1", "Feature map 1 (fuzz color or coat normal)", FeatureDebugViewKind::kFullscreen }
		};
	}

	void TruePBR::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		_records.Create();
		_decalLane = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<DecalLaneCB>());
		_decalLane->SetName("TruePBR/DecalLane");
		_glintNoise = render::CreateComputeTexture(kGlintNoiseSize, kGlintNoiseSize, DXGI_FORMAT_R32G32B32A32_FLOAT, "TruePBR/GlintNoise");
		_glintNoiseShader = util::RequireComputeShader("TruePBR/GlintNoise.CS", L"Data\\Shaders\\Common\\Glints\\noisegen.cs.hlsl");
		true_pbr::CreateForwardDrawBuffer();
		BuildEmissiveClamp(a_device);
	}

	void TruePBR::BuildEmissiveClamp(ID3D11Device* a_device)
	{
		try {
			_clampPass.Create(a_device);
			D3D11_BLEND_DESC blend{};
			auto& target = blend.RenderTarget[0];
			target.BlendEnable = TRUE;
			target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
			target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_ONE;
			target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_MIN;
			// The alpha carries the vertex occlusion.
			target.RenderTargetWriteMask = kRgbMask;
			DX::ThrowIfFailed(a_device->CreateBlendState(&blend, _clampBlend.put()));
			render::annotation::SetName(_clampBlend.get(), "TruePBR/EmissiveClamp.Blend");
			_clampShader = util::CompilePixelShader(L"Data\\Shaders\\FO4\\TruePBR\\EmissiveClampPS.hlsl");
		} catch (const std::exception& e) {
			Log()->warn("The emissive clamp pass is unavailable: {}", e.what());
		}
		if (!_clampShader)
			Log()->warn("The emissive clamp pass is unavailable; fallback prepass draws can exceed 1.");
	}

	void TruePBR::ClampFallbackEmission()
	{
		if (engine::GetShaderInjectionNativeDraws(engine::ShaderInjectionTarget::kDeferredPrepass) == 0 || !_floatEmissiveRequested.load(std::memory_order_relaxed) || !_clampShader || !_clampPass.Ready())
			return;
		auto* context = engine::GetImmediateContext();
		auto* target = engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kGBufferEmissive);
		auto* texture = engine::GetRenderTargetTexture(RE::BSGraphics::RenderTargetID::kGBufferEmissive);
		auto* material = engine::GetRenderTargetSRV(RE::BSGraphics::RenderTargetID::kGBufferAmbient);
		if (!context || !target || !texture || !material)
			return;
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		const render::FullscreenPass::Scope pass(_clampPass, context, target, desc.Width, desc.Height);
		if (!pass.IsActive())
			return;
		render::annotation::ScopedEvent timing("TruePBR/EmissiveClamp");
		constexpr float kBlendFactor[4]{};
		context->OMSetBlendState(_clampBlend.get(), kBlendFactor, 0xFFFFFFFFu);
		context->PSSetShaderResources(0, 1, &material);
		pass.Draw(_clampShader.get());
		_clampFrames.fetch_add(1, std::memory_order_relaxed);
	}

	bool TruePBR::EnabledThisFrame() noexcept
	{
		const auto* graphics = engine::GetGraphicsState();
		const auto frame = graphics ? graphics->frameCount : 0u;
		if (frame != _latchedFrame) {
			_latchedFrame = frame;
			// Last frame's views: tagging needs both targets to exist.
			_latchedEnabled = IsInjectionOperational() && _records.SRV() && _f0Target &&
			                  engine::GetPrepassExtraTargetSRV(*_f0Target) &&
			                  engine::GetPrepassAuxSRV(engine::PrepassAuxChannel::kMaterialAO);
		}
		return _latchedEnabled;
	}

	void TruePBR::WriteSharedData(render::SharedFeatureDataCB& a_shared, render::FO4SharedDataCB& a_fo4)
	{
		a_shared.truePBRSettings.VertexAOStrength = _settings.VertexAOStrength;
		a_shared.truePBRSettings.EnableMicroShadows = _settings.EnableMicroShadows ? 1u : 0u;
		a_shared.truePBRSettings.MicroShadowStrength = _settings.MicroShadowStrength;
		a_fo4.EnabledTruePBR = EnabledThisFrame() ? 1u : 0u;
	}

	void TruePBR::BindRecordTable(ID3D11DeviceContext* a_context)
	{
		// Menus load materials while the world, and so Prepass, is paused.
		_records.Upload(a_context);
		if (auto* table = _records.SRV())
			engine::BindInjectionShaderResources(a_context, render::kTruePBRRecordTableSlot.first, 1, &table);
	}

	// Decal roots write the G-buffer, so they get no view of it.
	void TruePBR::BindDecalGroup(ID3D11DeviceContext* a_context)
	{
		BindRecordTable(a_context);
		if (!_decalLane)
			return;
		const auto group = true_pbr::CurrentDecalGroup();
		if (group != _uploadedDecalGroup) {
			_decalLane->Update(DecalLaneCB{ { group.record, group.emissive ? 1u : 0u, 0, 0 } });
			_uploadedDecalGroup = group;
		}
		auto* buffer = _decalLane->CB();
		engine::BindInjectionConstantBuffers(a_context, render::kTruePBRDecalDrawSlot, 1, &buffer);
	}

	bool TruePBR::RegisterMaterialTargets()
	{
		// Without a PBR material, the full-screen targets hold nothing.
		const auto active = [this] { return IsEnabled() && IsInjectionOperational() && true_pbr::Records().Count() != 0; };
		_f0Target = engine::RegisterPrepassExtraTarget(*this, { .name = "TruePBR/F0",
																  .rtvSlot = render::kTruePBRF0TargetSlot,
																  .format = DXGI_FORMAT_R16G16B16A16_UNORM,
																  .clear = { 0.04f, 0.04f, 0.04f, 0.0f },
																  .publishSlot = render::kTruePBRF0Slot.first,
																  .publishStages = engine::ShaderStageBit(engine::ShaderStage::kPixel) | engine::ShaderStageBit(engine::ShaderStage::kCompute),
																  .active = active,
																  // Terrain fades neutral F0 like color, and owns alpha where it wins.
																  .terrain = { engine::PrepassExtraWrite{ .blend = true, .mask = kRgbMask }, engine::PrepassExtraWrite{ .mask = D3D11_COLOR_WRITE_ENABLE_ALPHA }, engine::PrepassExtraWrite{ .mask = kRgbaMask } },
																  .materialMask = kRgbaMask });
		return _f0Target && engine::RegisterPrepassAuxChannel(*this, engine::PrepassAuxChannel::kMaterialAO, active);
	}

	bool TruePBR::RegisterForwardDefines()
	{
		const auto add = [](auto& a_provider, std::string_view a_name, const engine::ShaderDefineDeclaration& a_defines, std::string_view a_feature) {
			const auto* feature = FeatureManager::Get().Find(a_feature);
			return feature && engine::RegisterFeatureShaderBindings(a_name, a_provider.emplace(a_defines, *feature));
		};
		return add(_forwardCubemapDefines, "TruePBRForwardCubemaps", true_pbr::kForwardCubemapShaderDefines, "DynamicCubemaps") &&
		       add(_forwardParallaxDefines, "TruePBRForwardParallax", true_pbr::kForwardParallaxShaderDefines, "ExtendedMaterials");
	}

	void TruePBR::Load()
	{
		const bool registered = engine::RegisterFeatureShaderBindings(*this, [this](engine::ShaderReplacementRegistration& a_registration) {
			// Every stage reads the record table; shading adds the glint noise.
			const auto bindShading = [this](ID3D11DeviceContext* a_context) {
				BindRecordTable(a_context);
				if (_glintNoise)
					engine::BindInjectionShaderResources(a_context, render::kTruePBRGlintNoiseSlot.first, 1, std::array{ _glintNoise->srv.get() }.data());
			};
			const auto bindLighting = [bindShading](ID3D11DeviceContext* a_context) {
				bindShading(a_context);
				engine::BindGBufferViews(a_context);
				engine::BindGBufferEnvironmentView(a_context);
			};
			if (a_registration.targetId == engine::ShaderInjectionTarget::kDeferredPrepass)
				a_registration.bind = [this](ID3D11DeviceContext* a_context) { BindRecordTable(a_context); };
			else if (a_registration.targetId == engine::ShaderInjectionTarget::kBsdfComposite)
				a_registration.bind = [this, bindLighting](ID3D11DeviceContext* a_context) {
					if (engine::ActiveShaderInjectionVariantBinds(engine::ShaderInjectionTarget::kBsdfComposite, render::kTruePBRDecalDrawSlot))
						BindDecalGroup(a_context);
					else
						bindLighting(a_context);
				};
			else if (a_registration.targetId == engine::ShaderInjectionTarget::kBsLighting)
				a_registration.bind = [bindShading](ID3D11DeviceContext* a_context) {
					bindShading(a_context);
					true_pbr::BindForwardDraw(a_context);
				};
			else
				a_registration.bind = bindLighting;
		});
		const true_pbr::ShadingEnabled shading = []() noexcept { return GetSingleton()->EnabledThisFrame(); };
		if (!registered || !true_pbr::RegisterPrepassClassifier(*this, shading) || !RegisterMaterialTargets()) {
			FailLoad("True PBR prepass registration failed.");
			return;
		}
		// Editor IDs are recorded as forms load, so the cache must precede game data.
		engine::InstallEditorIDCache();
		// Tag hooks first and the parse last, so a partial install tags nothing.
		if (!true_pbr::InstallMaterialTagHooks() || !true_pbr::InstallTextureSetHooks() || !true_pbr::InstallDecalHooks(shading) || !true_pbr::InstallMaterialLoadHooks()) {
			FailLoad("True PBR material hooks failed to install.");
			return;
		}
		Log()->info("Installed hooks");
		const auto clampEmission = [this] { ClampFallbackEmission(); };
		if (!engine::RegisterPostDeferredPrePass(*this, clampEmission) || !engine::RegisterPostInterfacePrepass(*this, clampEmission)) {
			FailLoad("True PBR emissive clamp registration failed.");
			return;
		}
		if (!RegisterForwardDefines()) {
			FailLoad("True PBR forward shader registration failed.");
			return;
		}
		true_pbr::SubscribeForwardDraws(*this);
		// Last: the request cannot be undone.
		const bool floatEmissive = engine::RequestRenderTargetFormat(RE::BSGraphics::RenderTargetID::kGBufferEmissive, DXGI_FORMAT_R16G16B16A16_FLOAT);
		_floatEmissiveRequested.store(floatEmissive, std::memory_order_relaxed);
		if (!floatEmissive)
			Log()->warn("The emissive target stays 8-bit; PBR emission clips at 1.");
	}

	void TruePBR::OnDataLoaded()
	{
		const auto sets = true_pbr::TextureSetStats();
		Log()->info("Texture sets: {} probed, {} associated, {} cleared, {} decal keys.", sets.probed, sets.associated, sets.cleared, sets.decalKeys);
	}

	bool TruePBR::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "the debug views read b7");
	}

	void TruePBR::Prepass()
	{
		auto* context = engine::GetImmediateContext();
		if (context && _glintNoiseShader) {
			render::ComputePasses(context).Run(_glintNoiseShader.get(), { nullptr }, { _glintNoise->uav.get() }, kGlintNoiseSize, kGlintNoiseSize, 32, "TruePBR/GlintNoise");
			_glintNoiseShader = nullptr;
		}
		if (_emissiveFormat.load(std::memory_order_relaxed) != 0)
			return;
		if (auto* texture = engine::GetRenderTargetTexture(RE::BSGraphics::RenderTargetID::kGBufferEmissive)) {
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			_emissiveFormat.store(desc.Format, std::memory_order_relaxed);
		}
	}

	std::span<const FeatureDebugView> TruePBR::GetDebugViews() const noexcept { return kDebugViews; }

	FullscreenDebugData TruePBR::GetFullscreenDebugData() const noexcept
	{
		return { .owner = FullscreenDebugOwner::TruePBR, .mode = GetDebugView() };
	}

	void TruePBR::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		using namespace true_pbr;
		const auto lanes = engine::GetPrepassLaneStats();
		const auto sets = TextureSetStats();
		a_sink
			.Field("records", Records().Count())
			.Field("rejected", Notices().RejectedCount())
			.Field("texture_warnings", Notices().WarningCount())
			.Field("textured_draws", lanes.textured)
			.Field("bakes_kept_immediate", lanes.keptImmediate)
			.Field("blended_class_claims", lanes.blendedClaims)
			.Field("live_tags", Tags().Count())
			.Field("retag_conflicts", Tags().Conflicts())
			.Field("foreign_material_path", Tags().ForeignPaths())
			.Field("texture_sets", sets.associated)
			.Field("texture_sets_cleared", sets.cleared)
			.Field("float_emissive_requested", _floatEmissiveRequested.load(std::memory_order_relaxed))
			.Field("float_emissive", _emissiveFormat.load(std::memory_order_relaxed) == DXGI_FORMAT_R16G16B16A16_FLOAT)
			.Field("emissive_clamp_frames", _clampFrames.load(std::memory_order_relaxed))
			.Field("emissive_format", _emissiveFormat.load(std::memory_order_relaxed));
	}

	void TruePBR::DrawDebug()
	{
		using namespace true_pbr;
		dmui::ui::Text("Records: %zu  Live tagged materials: %zu", Records().Count(), Tags().Count());
		dmui::ui::Text("Rejected files: %zu  Texture warnings: %zu", Notices().RejectedCount(), Notices().WarningCount());
		if (const auto last = Notices().LastRejection(); !last.empty())
			dmui::ui::Text("Last rejection: %s", last.c_str());
		for (const auto& [id, live] : Tags().LiveByRecord()) {
			if (const auto* record = Records().Get(id))
				dmui::ui::Text("id %u  live %zu  %s", static_cast<unsigned>(id), live, record->name.c_str());
		}
	}

	void TruePBR::DrawSettings()
	{
		using namespace true_pbr;
		const auto records = Records().Count();
		ui::DrawStatusText(Log(), std::format("{} PBR material files loaded this session.", records), dmui::TextTone::kInherit);
		if (!IsEnabled() && records != 0)
			ui::DrawStatusText(Log(), "True PBR is switched off, but loaded PBR materials keep their PBR textures and render through vanilla shading until restart.", dmui::TextTone::kStatusWarning);
		const auto* extendedMaterials = FeatureManager::Get().Find("ExtendedMaterials");
		if (!extendedMaterials || !extendedMaterials->IsLoaded() || !extendedMaterials->IsEnabled())
			ui::DrawStatusText(Log(), "PBR parallax needs Extended Materials, which is not active; PBR surfaces render flat.", dmui::TextTone::kStatusWarning);
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "true-pbr-global", "Global Settings" }; section) {
			field(&Settings::VertexAOStrength);
			field(&Settings::EnableMicroShadows);
			if (_settings.EnableMicroShadows)
				field(&Settings::MicroShadowStrength);
		}
		_editor.Draw(_records);
	}

	namespace
	{
		cs::AutoRegister<TruePBR> _autoRegister;
	}
}
