#include "GlobalIllumination.h"

#include <array>
#include <utility>

#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/Raytracing/ClientSettingsUI.h"
#include "Render/Raytracing/EngineTargets.h"
#include "Render/RenderHooks.h"
#include "Render/ScopedContextState.h"
#include "Render/SharedData.h"
#include "Render/SharedDataLayout.h"
#include "Utils/CSUtil.h"

namespace cs::features
{
	namespace cert = render::cert;
	namespace raytracing = render::raytracing;

	namespace
	{
		constexpr const wchar_t* kCompositePath = L"Data\\Shaders\\FO4\\GlobalIllumination\\CompositeCS.hlsl";
		constexpr const wchar_t* kDebugPath = L"Data\\Shaders\\FO4\\GlobalIllumination\\DebugCS.hlsl";

		// GetDebugViews() order, from 1.
		enum class DebugView : std::uint32_t
		{
			kTraced = 1,
			kSceneBefore,
			kSceneAfter,
			kSkyHemisphere
		};

		// Between the world camera capture (-200) and the shared data refresh (Early), which publishes
		// whether this frame's ambient is replaced.
		constexpr auto kTracePriority = static_cast<engine::HookPriority>(-150);
	}

	GlobalIllumination* GlobalIllumination::GetSingleton()
	{
		static GlobalIllumination instance;
		return &instance;
	}

	bool GlobalIllumination::Configure(const toml::table& a_config, std::string& a_error)
	{
		return _live.Configure(a_config, a_error);
	}

	void GlobalIllumination::Load()
	{
		auto& runtime = raytracing::Runtime::Get();
		std::string error;
		if (!runtime.Load(error)) {
			FailLoad(std::move(error));
			return;
		}
		if (!engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Global Illumination shader contribution registration failed.");
			return;
		}

		const bool hooked =
			// The G-buffer is complete, decals included, and the lights have not run.
			engine::RegisterPostDeferredPrePass(*this, [this] { OnPostDeferredPrePass(); }, kTracePriority) &&
			// FO4: before water, whose refraction then carries the indirect light of what is under it.
			engine::RegisterPostForwardSky(*this, [this] { OnPostForwardSky(); }, engine::HookPriority::InnermostPost);
		if (!hooked) {
			FailLoad("Global Illumination needs the deferred prepass and forward sky render hooks.");
			return;
		}

		runtime.AddClient({
			.mode = cert::Mode::kGlobalIllumination,
			.executePass = "GlobalIllumination::Execute",
			.renderer = raytracing::ToCertRenderer(_settings),
			.wantsTrace = [this] { return WantsTrace(); },
			.prepareTrace = [this] { return _composite.EnsureTarget(); },
			.buildSettings = [this] { return BuildSettings(); },
		});
	}

	bool GlobalIllumination::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error);
	}

	void GlobalIllumination::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		_compositeCS = cs::util::RequireComputeShader("GlobalIllumination/Composite.CS", kCompositePath);
		_debugCS = cs::util::RequireComputeShader("GlobalIllumination/Debug.CS", kDebugPath);
		_composite.Create(a_device);
		_debugState = render::CreateContextState(a_device);
		_shadersReady = true;
	}

	cert::Settings GlobalIllumination::BuildSettings() const
	{
		const auto& s = _settings;
		auto settings = raytracing::ToCert(s);
		settings.raytracing.resolutionScale = s.ResolutionScale;
		// FO4: composited before water, so the traced surface is the one below it.
		settings.raytracing.waterIndirectLighting = false;
		settings.advanced.hairBSDF = cert::HairBSDF::kNone;
		// The raster scene supplies the G-buffer and the direct light.
		settings.experimental.pathTracingCull = cert::PTCullMode::kDisabled;
		return settings;
	}

	void GlobalIllumination::OnEnabledChanged(bool) noexcept
	{
		raytracing::Runtime::Get().MarkSettingsDirty();
	}

	bool GlobalIllumination::TracedThisFrame() const
	{
		return _tracedFrame && _tracedFrame == engine::GetFrameCount();
	}

	void GlobalIllumination::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		a_fo4.EnabledGlobalIllumination = TracedThisFrame() ? 1u : 0u;
	}

	void GlobalIllumination::OnPostDeferredPrePass()
	{
		_tracedFrame.reset();
		auto& runtime = raytracing::Runtime::Get();
		if (!runtime.IsServing(cert::Mode::kGlobalIllumination) || !WantsTrace())
			return;
		if (runtime.Trace())
			_tracedFrame = engine::GetFrameCount();
	}

	void GlobalIllumination::OnPostForwardSky()
	{
		if (!TracedThisFrame())
			return;
		_tracedFrame.reset();
		auto& runtime = raytracing::Runtime::Get();
		auto* context = runtime.Context();
		const bool beforeComposite = static_cast<DebugView>(GetDebugView()) == DebugView::kSceneBefore;
		if (beforeComposite)
			UpdateDebugTexture(context);
		_composite.UpdateConstants(context);
		_composite.Run(context, _compositeCS.get(), runtime.Main(), render::GetCanonicalSceneDepthSRV());
		if (!beforeComposite)
			UpdateDebugTexture(context);
	}

	std::span<const FeatureDebugView> GlobalIllumination::GetDebugViews() const noexcept
	{
		static constexpr auto view = [](std::string_view a_id, std::string_view a_label) {
			return FeatureDebugView{ .id = a_id, .label = a_label, .kind = FeatureDebugViewKind::kTexturePreview, .textureProvider = [](const Feature& a_feature) {
										return static_cast<const GlobalIllumination&>(a_feature).GetDebugTexture();
									} };
		};
		static constexpr std::array views{
			view("traced_light", "Traced indirect light"),
			view("scene_before", "Scene without indirect light"),
			view("scene_after", "Scene with indirect light"),
			view("sky_hemisphere", "Sky hemisphere")
		};
		return views;
	}

	void GlobalIllumination::OnDebugViewSelected(std::uint32_t a_previous) noexcept
	{
		if (a_previous != GetDebugView())
			_debugTexture.reset();
	}

	FeatureDebugTexture GlobalIllumination::GetDebugTexture() const
	{
		if (!_debugTexture)
			return { .unavailableText = "Waiting for a frame traced by Global Illumination." };
		return { .texture = _debugTexture->srv.get(), .width = _debugTexture->desc.Width, .height = _debugTexture->desc.Height };
	}

	void GlobalIllumination::UpdateDebugTexture(ID3D11DeviceContext* a_context)
	{
		const auto& runtime = raytracing::Runtime::Get();
		ID3D11ShaderResourceView* source = nullptr;
		std::uint32_t width = runtime.Width();
		std::uint32_t height = runtime.Height();
		switch (static_cast<DebugView>(GetDebugView())) {
		case DebugView::kTraced:
			source = runtime.Main();
			break;
		case DebugView::kSceneBefore:
		case DebugView::kSceneAfter:
			source = engine::GetRenderTargetSRV(raytracing::kSceneColor);
			break;
		case DebugView::kSkyHemisphere:
			source = runtime.SkyHemisphere();
			width = height = raytracing::Runtime::kSkyHemisphereSize;
			break;
		}
		if (!source)
			return;

		if (!_debugTexture || _debugTexture->desc.Width != width || _debugTexture->desc.Height != height) {
			const CD3D11_TEXTURE2D_DESC desc{ DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
			auto texture = std::make_unique<buffer::Texture2D>(desc);
			texture->CreateSRV();
			texture->CreateUAV();
			texture->SetName("GlobalIllumination/Debug.Texture", "GlobalIllumination/Debug.SRV", "GlobalIllumination/Debug.UAV");
			_debugTexture = std::move(texture);
		}

		render::annotation::ScopedEvent event("GlobalIllumination::Debug");
		render::ScopedContextState scope(a_context, _debugState.get());
		auto* uav = _debugTexture->uav.get();
		a_context->CSSetShader(_debugCS.get(), nullptr, 0);
		a_context->CSSetShaderResources(0, 1, &source);
		a_context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
		a_context->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
	}

	void GlobalIllumination::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		const raytracing::ClientSettingsUI shared{ field };
		shared.DrawStatus();
		if (raytracing::Runtime::Get().IsServing(cert::Mode::kPathTracing))
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusWarning), "%s", "Path Tracing is currently active and takes precedence over Global Illumination.");

		const auto& draft = _live.Draft();
		if (const ui::Section section{ "global-illumination-general", "General" }; section) {
			shared.DrawGeneral();
			if (draft.Denoiser == cert::Denoiser::kNRDReblur || draft.Denoiser == cert::Denoiser::kNRDRelax)
				field(&Settings::ResolutionScale, { .format = "%.2f" });
		}
		shared.DrawNRD();
		shared.DrawLighting();
		if (const ui::Section section{ "global-illumination-material", "Material" }; section)
			shared.DrawMaterial();
		shared.DrawSHaRC();
		if (const ui::Section section{ "global-illumination-advanced", "Advanced" }; section) {
			shared.DrawWater();
			shared.DrawBackend();
		}
	}

	void GlobalIllumination::DrawDebug()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		raytracing::ClientSettingsUI{ field }.DrawDiagnostics();
	}

	static AutoRegister<GlobalIllumination> _autoRegister;
}
