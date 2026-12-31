#include "HDRDisplay.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>

#include "Api/CommunityShadersAPI.h"
#include "HDRDetection.h"
#include "Log.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameState.h"
#include "Render/HookRegistry.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Render/ScreenshotSites.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedDataLayout.h"
#include "Render/TemporalPipeline.h"
#include "Utils/CSUtil.h"
#include "World/Sky.h"

#include <array>
#include <cmath>
#include <utility>

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.hdrdisplay");

		// SharedData::HDRData.w: how the frame is framed for the tonemap.
		constexpr float kMenuSceneGameplay = 0.0f;
		constexpr float kMenuScenePaused = 0.58f;
		constexpr float kMenuSceneMainOrLoading = 1.0f;

		// Stores copy RT0; HDR gamma luma in TAA history exceeds 1, UNORM8 clamps it.
		constexpr std::array kPromotedTargets{
			RE::BSGraphics::RenderTargetID::kMenuBackground,
			RE::BSGraphics::RenderTargetID::kPauseFreezeFrame,
			RE::BSGraphics::RenderTargetID::kTemporalAAHistory0,
			RE::BSGraphics::RenderTargetID::kTemporalAAHistory1,
		};
		constexpr auto kHdrSceneFormat = static_cast<RE::BSGraphics::Format>(DXGI_FORMAT_R16G16B16A16_FLOAT);

		// The frame is gamma 2.2, so a linear scale is a power of the same factor.
		[[nodiscard]] float GammaScale(float a_linear) noexcept
		{
			return std::pow(a_linear, 1.0f / 2.2f);
		}

		struct RenderTargetManager_CreateRenderTarget
		{
			static void thunk(RE::BSGraphics::RenderTargetManager* a_manager, RE::BSGraphics::RenderTargetID a_id,
				const RE::BSGraphics::RenderTargetProperties* a_properties, RE::BSGraphics::RenderTargetCreationMode a_mode)
			{
				if (a_properties && std::ranges::contains(kPromotedTargets, a_id) &&
					render::TemporalPipeline::Get().IsHdrContainerActive()) {
					auto promoted = *a_properties;
					promoted.format = kHdrSceneFormat;
					func(a_manager, a_id, &promoted, a_mode);
					return;
				}
				func(a_manager, a_id, a_properties, a_mode);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The SDR copy shows the scene at white and the interface lifted, as on screen.
		struct ScreenshotCopy
		{
			static void thunk(std::int32_t a_source, std::int32_t a_destination)
			{
				engine::RenderTargetSwap unseeded;
				if (const auto* frame = HDRDisplay::GetSingleton()->UnseedFrame()) {
					unseeded.Apply(RE::BSGraphics::RenderTargetID::kFrameBuffer,
						frame->resource.get(), frame->srv.get(), frame->rtv.get());
				}
				func(a_source, a_destination);
				unseeded.Restore();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Only the depth-of-field blur source caps; bloom and exposure keep HDR.
		struct DepthOfField_Render
		{
			static void thunk(RE::ImageSpaceEffect* a_this, RE::BSTriShape* a_geometry, RE::ImageSpaceEffectParam* a_param)
			{
				if (!HDRDisplay::GetSingleton()->IsHdrActive()) {
					func(a_this, a_geometry, a_param);
					return;
				}
				const auto clamp = engine::ScopeShaderVariantDefine(hdr_display_shader::kDepthOfFieldSource);
				func(a_this, a_geometry, a_param);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		void InstallScreenshotCopy()
		{
			static bool installed = false;
			if (installed)
				return;
			const std::array sites{ engine::screenshot::kSwapCopy, engine::screenshot::kCameraPathCopy };
			if (const auto result = engine::InstallCallSites<ScreenshotCopy>(sites); !result)
				L->error("Engine screenshots keep the interface seed: {}", result.error());
			else
				installed = true;
		}
	}

	HDRDisplay* HDRDisplay::GetSingleton()
	{
		static HDRDisplay instance;
		return &instance;
	}

	void HDRDisplay::SeedFromDisplay(HWND a_window)
	{
		_window.store(a_window, std::memory_order_release);
		const auto capability = hdr_display::QueryDisplayCapability(a_window);
		if (!capability)
			return;
		L->info("HDR display detection: supported={}, enabled={}", capability->hdrSupported, capability->hdrEnabled);
		_displaySupportsHdr.store(capability->hdrSupported, std::memory_order_release);
		_windowsHdrOn.store(capability->hdrEnabled, std::memory_order_release);
		_displayPeakNits.store(hdr_display::QueryDisplayPeakNits(a_window).value_or(0.0f), std::memory_order_release);
		_displayKnown.store(true, std::memory_order_release);
		if (_settings.autoDetected)
			return;
		std::string error;
		if (!FeatureManager::Get().CommitLiveSettings(
				*this, toml::table{ { "enableHDR", capability->hdrEnabled }, { "autoDetected", true } },
				settings::Scope::kImmediate, settings::Persist::kNow, "HDRDisplay::SeedFromDisplay", error, false))
			L->error("HDR display seeding failed: {}", error);
	}

	void HDRDisplay::RefreshDisplay() noexcept
	{
		const auto window = _window.load(std::memory_order_acquire);
		if (!window || !_displayKnown.load(std::memory_order_acquire))
			return;
		const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch())
		                     .count();
		auto last = _lastDisplayCheckMs.load(std::memory_order_relaxed);
		if (now - last < kDisplayPollMs || !_lastDisplayCheckMs.compare_exchange_strong(last, now))
			return;
		const auto capability = hdr_display::QueryDisplayCapability(window);
		if (!capability)
			return;
		if (_windowsHdrOn.exchange(capability->hdrEnabled, std::memory_order_acq_rel) != capability->hdrEnabled) {
			L->info("Windows HDR is now {} for the game monitor", capability->hdrEnabled ? "on" : "off");
			_displayPeakNits.store(hdr_display::QueryDisplayPeakNits(window).value_or(0.0f), std::memory_order_release);
		}
		_displaySupportsHdr.store(capability->hdrSupported, std::memory_order_release);
	}

	bool HDRDisplay::IsHdrActive() const noexcept
	{
		return _settings.enableHDR && _windowsHdrOn.load(std::memory_order_acquire) &&
		       render::TemporalPipeline::Get().IsHdrContainerActive();
	}

	const buffer::Texture2D* HDRDisplay::ComposeCapture(bool a_hdr, ID3D11ShaderResourceView* a_scene)
	{
		auto settings = GetOutputSettings();
		settings.enabled = a_hdr;
		if (a_scene)
			settings.uiBrightness = 1.0f;
		auto* source = a_scene ? a_scene : engine::GetRenderTargetSRV(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		return source ? _capture.Compose(*source, settings) : nullptr;
	}

	const buffer::Texture2D* HDRDisplay::UnseedFrame()
	{
		const float seed = _seed.load(std::memory_order_acquire);
		auto* context = engine::GetImmediateContext();
		auto* frame = engine::GetRenderTargetTexture(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		if (seed == 1.0f || !context || !frame)
			return nullptr;
		const auto* copy = _capture.Copy(*context, *frame);
		if (!copy || !ScaleTarget(*context, *copy->rtv, copy->desc.Width, copy->desc.Height, GammaScale(seed)))
			return nullptr;
		return copy;
	}

	render::hdr::OutputSettings HDRDisplay::GetOutputSettings() const noexcept
	{
		return {
			.enabled = _settings.enableHDR && _windowsHdrOn.load(std::memory_order_acquire),
			.windowsHdr = _windowsHdrOn.load(std::memory_order_acquire),
			.paperWhite = static_cast<float>(_settings.paperWhite),
			.peakNits = static_cast<float>(_settings.peakNits),
			.uiBrightness = _seed.load(std::memory_order_acquire)
		};
	}

	void HDRDisplay::Load()
	{
		static bool renderTargetsInstalled = false;
		if (!engine::EnsureDetourInstalled<RenderTargetManager_CreateRenderTarget>(
				renderTargetsInstalled, RE::ID::BSGraphics::RenderTargetManager::CreateRenderTarget, "RenderTargetManager::CreateRenderTarget")) {
			FailLoad("HDR Display could not hook render target creation.");
			return;
		}
		InstallScreenshotCopy();
		static bool depthOfFieldInstalled = false;
		if (!std::exchange(depthOfFieldInstalled, true))
			stl::write_vfunc<0x1, DepthOfField_Render>(RE::VTABLE::ImageSpaceEffectDepthOfField[0]);
		if (!engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("HDR Display could not register its imagespace shader define.");
			return;
		}
		if (!engine::RegisterSceneFinal(*this, [this] { SeedInterface(); }, engine::HookPriority::OutermostPost) || !render::RegisterPostSwap(*this, [this] { _seed.store(1.0f, std::memory_order_release); })) {
			FailLoad("HDR Display needs the imagespace and frame boundary hooks.");
			return;
		}
	}

	void HDRDisplay::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		try {
			_scalePass.Create(a_device);
			D3D11_BLEND_DESC blendDesc{};
			auto& target = blendDesc.RenderTarget[0];
			target.BlendEnable = TRUE;
			// dst * src.rgb; alpha is kept.
			target.SrcBlend = D3D11_BLEND_ZERO;
			target.DestBlend = D3D11_BLEND_SRC_COLOR;
			target.BlendOp = D3D11_BLEND_OP_ADD;
			target.SrcBlendAlpha = D3D11_BLEND_ZERO;
			target.DestBlendAlpha = D3D11_BLEND_ONE;
			target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			DX::ThrowIfFailed(a_device->CreateBlendState(&blendDesc, _scaleBlend.put()));
			render::annotation::SetName(_scaleBlend.get(), "HDRDisplay/Scale.Blend");
			D3D11_BUFFER_DESC constants{};
			constants.ByteWidth = 16;
			constants.Usage = D3D11_USAGE_DYNAMIC;
			constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			constants.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			DX::ThrowIfFailed(a_device->CreateBuffer(&constants, nullptr, _scaleConstants.put()));
			render::annotation::SetName(_scaleConstants.get(), "HDRDisplay/Scale.Constants");
			_scalePS = util::CompilePixelShader("HDRDisplay/ScalePS", L"Data\\Shaders\\HDRDisplay\\ScalePS.hlsl");
		} catch (const std::exception& e) {
			L->error("The interface brightness pass could not be built: {}", e.what());
		}
		if (!_scalePS || !_scalePass.Ready() || !_scaleBlend || !_scaleConstants)
			FailLoad("HDR Display could not build its interface brightness pass.");
	}

	void HDRDisplay::SeedInterface()
	{
		// Render_UI rewrote the frame buffer, so an earlier seed is gone.
		_seed.store(1.0f, std::memory_order_release);
		const float brightness = _settings.uiBrightness;
		// Upstream leaves the interface unscaled in the main menu and loading screens.
		if (brightness == 1.0f || !IsHdrActive() || render::GetFrameState().mainOrLoading)
			return;
		auto* context = engine::GetImmediateContext();
		auto* target = engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		auto* frame = engine::GetRenderTargetTexture(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		if (!context || !target || !frame)
			return;
		D3D11_TEXTURE2D_DESC desc{};
		frame->GetDesc(&desc);
		render::annotation::ScopedEvent annotationScope("HDRDisplay/SeedInterface");
		if (ScaleTarget(*context, *target, desc.Width, desc.Height, GammaScale(1.0f / brightness)))
			_seed.store(brightness, std::memory_order_release);
	}

	bool HDRDisplay::ScaleTarget(ID3D11DeviceContext& a_context, ID3D11RenderTargetView& a_target,
		UINT a_width, UINT a_height, float a_scale)
	{
		if (!_scalePS)
			return false;
		const std::array<float, 4> constants{ a_scale };
		if (FAILED(engine::WriteDiscard(&a_context, _scaleConstants.get(), constants)))
			return false;
		const render::FullscreenPass::Scope pass(_scalePass, &a_context, &a_target, a_width, a_height);
		if (!pass.IsActive())
			return false;
		constexpr float kBlendFactor[4]{};
		a_context.OMSetBlendState(_scaleBlend.get(), kBlendFactor, 0xFFFFFFFFu);
		auto* buffer = _scaleConstants.get();
		a_context.PSSetConstantBuffers(0, 1, &buffer);
		pass.Draw(_scalePS.get());
		return true;
	}

	void HDRDisplay::WriteSharedFrameData(render::SharedDataCB& a_shared)
	{
		const auto frame = render::GetFrameState();
		float menuScene = kMenuSceneGameplay;
		if (frame.mainOrLoading)
			menuScene = kMenuSceneMainOrLoading;
		else if (frame.paused)
			menuScene = kMenuScenePaused;
		a_shared.HDRData = {
			IsHdrActive() ? 1.0f : 0.0f,
			static_cast<float>(_settings.paperWhite),
			static_cast<float>(_settings.peakNits),
			menuScene
		};
	}

	void HDRDisplay::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);

		if (const ui::Section section{ "hdr-display-output", { .title = "Output" } }; section) {
			if (!render::TemporalPipeline::Get().IsHdrContainerActive())
				ui::Text("HDR is off. It needs windowed or borderless mode, and Windows HDR on before you start the game.", { .tone = ui::Tone::kDisabled, .wrap = true });
			else if (_displayKnown.load(std::memory_order_acquire))
				ui::Text(_windowsHdrOn.load(std::memory_order_acquire)       ? "Windows HDR is on." :
						 _displaySupportsHdr.load(std::memory_order_acquire) ? "Windows HDR is off for this display." :
																			   "This display does not report HDR.",
					{ .tone = ui::Tone::kDisabled, .wrap = true });
			field(&Settings::enableHDR);
			const bool hdrOff = !field.Values().enableHDR;
			{
				// Windows HDR shows the SDR picture at paper white too.
				const ui::Disabled unused{ hdrOff && !_windowsHdrOn.load(std::memory_order_acquire) };
				field(&Settings::paperWhite, { .format = "%d nits", .clamp = true });
			}
			const ui::Disabled off{ hdrOff };
			field(&Settings::peakNits, { .format = "%d nits", .logarithmic = true, .clamp = true });
			if (const float peak = _displayPeakNits.load(std::memory_order_acquire); peak > 0.0f)
				ui::Text(std::format("Your display reports a peak of {:.0f} nits.", peak), { .tone = ui::Tone::kDisabled, .wrap = true });
			field(&Settings::uiBrightness, { .format = "%.2fx", .clamp = true });
		}
	}

	namespace
	{
		cs::AutoRegister<HDRDisplay> _autoRegister;
	}
}

extern "C" DLLEXPORT bool CS_GetHdrOutputState(CS_HdrOutputState* a_state) noexcept
{
	// Callers built before sceneEncoding pass a struct that ends at peakNits.
	if (!a_state || a_state->size < offsetof(CS_HdrOutputState, sceneEncoding))
		return false;
	const auto* hdr = cs::features::HDRDisplay::GetSingleton();
	const auto settings = hdr->GetOutputSettings();
	const auto written = std::min<std::size_t>(a_state->size, sizeof(CS_HdrOutputState));
	const CS_HdrOutputState state{
		.size = static_cast<uint32_t>(written),
		.hdrActive = hdr->IsHdrActive() ? 1u : 0u,
		.paperWhiteNits = settings.paperWhite,
		.peakNits = settings.peakNits,
		.sceneEncoding = CS_HdrSceneEncoding_LinearPaperWhite,
		.lutOutputEncoding = CS_HdrLutOutputEncoding_SignedGamma22PaperWhite,
	};
	std::memcpy(a_state, &state, written);
	return true;
}
