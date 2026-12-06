#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "HDRCapture.h"
#include "HDRDisplaySettings.h"
#include "Render/Engine.h"
#include "Render/FullscreenPass.h"
#include "Render/HdrCompose.h"
#include "ShaderDefines.h"

#include <Windows.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <atomic>

namespace cs::features
{
	// HDR through the presenter's container; the UI draws onto the fp16 scene.
	class HDRDisplay : public ShaderFeature<hdr_display_shader::kShaderDefines>
	{
	public:
		using Settings = hdr_display::Settings;

		static HDRDisplay* GetSingleton();

		std::string_view GetName() const override { return "HDRDisplay"; }
		std::string_view GetDisplayName() const override { return "HDR Display"; }
		bool SupportsEnableToggle() const override { return false; }
		bool FollowsShaderOwnership() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kDisplay; }
		std::string GetFeatureSummary() const override
		{
			return "HDR10 output for HDR displays with configurable paper white and peak brightness.";
		}

		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void WriteSharedFrameData(render::SharedDataCB& a_shared) override;
		void DrawSettings() override;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// uiBrightness is the interface seed the frame drawn so far carries.
		[[nodiscard]] render::hdr::OutputSettings GetOutputSettings() const noexcept;

		// First run only: HDR starts on when Windows HDR is on for the game's monitor.
		void SeedFromDisplay(HWND a_window);
		// Rereads Windows HDR for the monitor the window is on, once a second.
		void RefreshDisplay() noexcept;

		// Windows HDR is on for the game's monitor; the container needs it at launch.
		[[nodiscard]] bool IsWindowsHdrOn() const noexcept { return _windowsHdrOn.load(std::memory_order_acquire); }

		// True while the frame renders HDR: enabled, with a container to present it.
		[[nodiscard]] bool IsHdrActive() const noexcept;

		// The drawn frame, or a_scene (its pre-UI copy), as PQ (a_hdr) or gamma 2.2.
		[[nodiscard]] const buffer::Texture2D* ComposeCapture(bool a_hdr, ID3D11ShaderResourceView* a_scene = nullptr);
		// The drawn frame with the interface seed undone; null when it has none.
		[[nodiscard]] const buffer::Texture2D* UnseedFrame();

	private:
		HDRDisplay() = default;

		// Render_UI rewrites the frame buffer, so its seed is gone until reapplied.
		void ArmSeed() noexcept;
		// The scene is final: pre-scale it by 1 / interface brightness, once.
		void SeedInterface();
		// Multiplies a_target by a_scale; false if the pass could not run.
		[[nodiscard]] bool ScaleTarget(ID3D11DeviceContext& a_context, ID3D11RenderTargetView& a_target,
			UINT a_width, UINT a_height, float a_scale);

		settings::LiveSettings<hdr_display::kSchema> _live{ { .normalize = [](Settings& a_settings) {
																  // Paper white stays below peak, as upstream clamps it.
																  a_settings.paperWhite = std::min(a_settings.paperWhite, a_settings.peakNits - 1); },
			// Defaults re-seed from the display, like upstream.
			.defaults = [this] {
				Settings defaults;
				defaults.enableHDR = _windowsHdrOn.load(std::memory_order_acquire);
				defaults.autoDetected = _settings.autoDetected;
				return defaults; } } };
		const Settings& _settings = _live.Get();
		hdr_display::CaptureComposer _capture;
		render::FullscreenPass _scalePass;
		winrt::com_ptr<ID3D11PixelShader> _scalePS;
		winrt::com_ptr<ID3D11BlendState> _scaleBlend;
		winrt::com_ptr<ID3D11Buffer> _scaleConstants;
		bool _seedArmed = false;  // Render thread only.
		std::atomic<float> _seed{ 1.0f };
		std::atomic_bool _displayKnown{ false };
		std::atomic_bool _displaySupportsHdr{ false };
		std::atomic_bool _windowsHdrOn{ false };
		static constexpr std::int64_t kDisplayPollMs = 1000;
		std::atomic<HWND> _window{ nullptr };
		std::atomic<std::int64_t> _lastDisplayCheckMs{ 0 };
	};
}
