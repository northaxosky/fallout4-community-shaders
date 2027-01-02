#include "VanillaPBR.h"

#include "DynamicCubemaps.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/ForwardDraw.h"
#include "Render/FrameBindings.h"
#include "Render/GBufferViews.h"
#include "Render/ShaderFamilyDescriptor.h"
#include "Render/SharedData.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"

namespace cs::features
{
	namespace
	{
		constexpr std::array kDebugViews{
			FeatureDebugView{ "live", "Live sample (conditioned)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "authored", "Authored sample", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "environment", "Final environment (iblColor)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "live-lod", "Live LOD (red: raised to the authored blur)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "live-light", "Live reflection light (ambient only)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "live-occlusion", "Live specular occlusion (SSGI, without native AO)", FeatureDebugViewKind::kFullscreen },
			FeatureDebugView{ "metalness", "Metalness", FeatureDebugViewKind::kFullscreen }
		};

		// Glass adds its own light and dims each channel behind it separately.
		D3D11_BLEND_DESC DeriveGlassBlend(D3D11_BLEND_DESC a_desc)
		{
			auto& target = a_desc.RenderTarget[0];
			target.SrcBlend = D3D11_BLEND_ONE;
			target.DestBlend = D3D11_BLEND_INV_SRC1_COLOR;
			return a_desc;
		}

		// FO4_EFFECT_GLASS in FO4\EffectGlass.hlsli.
		bool IsGlassVariant() noexcept
		{
			const auto has = [](std::string_view a_define) { return engine::ActiveShaderInjectionVariantHasDefine(engine::ShaderInjectionTarget::kEffect, a_define); };
			return has("ENVMAP") && has("VANILLA_PBR") && !has("PIPBOY_SCREEN") && !has("ENVCUBE_RAIN") && !has("ENVCUBE_SNOW") && !has("MULTBLEND");
		}
	}

	VanillaPBR* VanillaPBR::GetSingleton()
	{
		static VanillaPBR instance;
		return &instance;
	}

	void VanillaPBR::Load()
	{
		if (!engine::RegisterFeatureShaderBindings(*this, [this](engine::ShaderReplacementRegistration& registration) {
				using Target = engine::ShaderInjectionTarget;
				if (registration.targetId == Target::kBsdfComposite)
					registration.bind = [this](ID3D11DeviceContext* a_context) {
						if (!engine::ActiveCompositeHasVanillaPbrEnvironment())
							return;
						if (_blurMatchActive)
							_blurMatch.CaptureAuthored(a_context);
						BindMaterialInputs(a_context);
					};
				else if (registration.targetId == Target::kBsdfLight || registration.targetId == Target::kDfTiledLighting)
					registration.bind = [this](ID3D11DeviceContext* a_context) { BindMaterialInputs(a_context); };
				else if (registration.targetId == Target::kEffect)
					registration.bind = [this](ID3D11DeviceContext* a_context) { BindGlassBlend(a_context); };
			})) {
			FailLoad("Vanilla PBR shader contribution registration failed.");
			return;
		}
		render::forward_draw::Subscribe(this, "Vanilla PBR glass", { engine::ShaderInjectionTarget::kEffect }, [](const render::forward_draw::Draw& a_draw) {
			// First-person effects are weapon sights and the Pip-Boy's glass.
			const auto& self = *GetSingleton();
			if (self._settings.glass && self.IsEnabled() && a_draw.inWorld && !a_draw.firstPerson && a_draw.sourceAlphaBlend)
				render::forward_draw::AddExtraFlag(render::forward_draw::kGlass);
		});
		if (!vanilla_pbr::BlurMatch::InstallSlotTracking())
			Log()->warn("Envmap slot tracking unavailable; a reused slot keeps its old blur until re-profiled.");
	}

	void VanillaPBR::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		_blurMatchCreated.store(_blurMatch.Create(a_device, *Log()), std::memory_order_release);
	}

	void VanillaPBR::OnEnabledChanged(bool a_enabled) noexcept
	{
		if (!a_enabled)
			_releaseBlurMatch.store(true, std::memory_order_release);
	}

	void VanillaPBR::Prepass()
	{
		auto* context = engine::GetImmediateContext();
		if (!context)
			return;
		if (_releaseBlurMatch.exchange(false, std::memory_order_acq_rel))
			_blurMatch.Release();
		// Unbound first: the table is rewritten as a compute output.
		_table = nullptr;
		engine::BindFrameShaderResources(context, engine::ShaderStage::kPixel, cs::render::kVanillaPbrEnvmapTableSlot, 1, &_table);
		_blurMatchActive = IsEnabled() && _blurMatchCreated.load(std::memory_order_acquire);
		if (!_blurMatchActive)
			return;
		auto* cubemaps = DynamicCubemaps::GetSingleton();
		const bool live = _liveEnvironmentEnabled.load() && _liveEnvironmentReady.load();
		_table = _blurMatch.Update(context, live ? cubemaps->GetSharpReflectionsSRV() : nullptr, cubemaps->GetReflectionsGeneration());
		engine::BindFrameShaderResources(context, engine::ShaderStage::kPixel, cs::render::kVanillaPbrEnvmapTableSlot, 1, &_table);
	}

	void VanillaPBR::BindMaterialInputs(ID3D11DeviceContext* a_context) const
	{
		engine::BindInjectionShaderResources(a_context, cs::render::kVanillaPbrEnvmapTableSlot.first, 1, &_table);
		engine::BindGBufferViews(a_context);
		engine::BindGBufferEnvironmentView(a_context);
	}

	void VanillaPBR::BindGlassBlend(ID3D11DeviceContext* a_context)
	{
		if (!render::forward_draw::HasExtraFlag(render::forward_draw::kGlass) || !IsGlassVariant())
			return;
		winrt::com_ptr<ID3D11BlendState> bound;
		std::array<FLOAT, 4> factor{};
		UINT sampleMask = 0;
		a_context->OMGetBlendState(bound.put(), factor.data(), &sampleMask);
		if (!bound || !engine::CaptureShaderInjectionBlendState(a_context))
			return;
		a_context->OMSetBlendState(_glassBlend.Resolve(bound.get(), 0, [](const D3D11_BLEND_DESC& a_desc) { return std::optional{ DeriveGlassBlend(a_desc) }; }), factor.data(), sampleMask);
		_glassDraws.fetch_add(1, std::memory_order_relaxed);
	}

	bool VanillaPBR::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!render::IsSharedDataReady()) {
			a_error = "Vanilla PBR requires the shared b7 substrate";
			return false;
		}
		return true;
	}

	void VanillaPBR::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		a_fo4.VanillaPBREnable = 1u;
		a_fo4.VanillaPBREnableGGX = _settings.EnableGGX;
		a_fo4.VanillaPBREnableEyeSpecialHandling = _settings.EnableEyeSpecialHandling;
		a_fo4.VanillaPBRRoughnessMultiplier = _settings.RoughnessMultiplier;
		a_fo4.VanillaPBRSpecularRoughnessBlend = _settings.SpecularRoughnessBlend;
		a_fo4.VanillaPBRBaseF0Multiplier = _settings.BaseF0Multiplier;
		a_fo4.VanillaPBRMinF0 = _settings.MinF0;
		a_fo4.VanillaPBRMetalTint = _settings.metalTint;
		a_fo4.VanillaPBRSplitScreen = _settings.SplitScreen;
		a_fo4.VanillaPBRSplitPosition = _settings.SplitPosition;
		a_fo4.VanillaPBRSplitMode = static_cast<std::uint32_t>(_settings.splitMode);
		const bool environmentReady = DynamicCubemaps::GetSingleton()->GetSharpReflectionsSRV() != nullptr;
		a_fo4.VanillaPBRLiveEnvironment = _settings.LiveEnvironment && environmentReady;
		_directEnabled = _settings.EnableGGX;
		_liveEnvironmentEnabled = _settings.LiveEnvironment;
		_liveEnvironmentReady = environmentReady;
	}

	void VanillaPBR::DrawSettings()
	{
		using namespace vanilla_pbr;
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "vanilla-pbr-general", { .title = "General" } }; section) {
			field(&Settings::EnableGGX, { .help = "More realistic shine from lights." });
			field(&Settings::EnableEyeSpecialHandling);
			field(&Settings::RoughnessMultiplier);
			field(&Settings::SpecularRoughnessBlend);
			field(&Settings::BaseF0Multiplier);
			field(&Settings::MinF0, { .help = "The least a non-metal surface can reflect." });
			field(&Settings::metalTint, { .help = "Colors a metal's shine and reflections with its own texture." });
			field(&Settings::LiveEnvironment, { .help = "Shiny objects reflect the world around you. Needs Dynamic Cubemaps." });
			field(&Settings::glass, { .help = "Glass reflects the world around it, most at shallow angles, and lets you see through." });
			field(&Settings::SplitScreen, { .help = "Splits the screen. The game's look is on the left, Vanilla PBR on the right." });
			field.Choice(&Settings::splitMode, { .help = "Picks which parts the split screen compares." });
			field(&Settings::SplitPosition);
		}
	}

	std::span<const FeatureDebugView> VanillaPBR::GetDebugViews() const noexcept { return kDebugViews; }
	FullscreenDebugData VanillaPBR::GetFullscreenDebugData() const noexcept
	{
		return { .owner = FullscreenDebugOwner::VanillaPBR, .mode = GetDebugView() };
	}
	void VanillaPBR::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		a_sink.Field("direct_enabled", _directEnabled.load())
			.Field("live_environment_enabled", _liveEnvironmentEnabled.load())
			.Field("live_environment_ready", _liveEnvironmentReady.load())
			.Field("blur_match_authored_slots", _blurMatch.AuthoredSlots())
			.Field("blur_match_profiled_slots", _blurMatch.ProfiledSlots())
			.Field("blur_match_live_ready", _blurMatch.LiveReady())
			.Field("glass_draws", _glassDraws.load(std::memory_order_relaxed))
			.Field("injection_operational", IsInjectionOperational());
	}
	namespace
	{
		cs::AutoRegister<VanillaPBR> _autoRegister;
	}
}
