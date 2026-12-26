#pragma once

#include "CloudShadowsSettings.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "Features/CloudCaptureWindow.h"
#include "Render/FullscreenPass.h"
#include "Render/RgbaPreview.h"
#include "Render/SharedFeatureData.h"
#include "Render/SkyReflectionCube.h"
#include "ShaderDefines.h"

#include <d3d11.h>
#include <d3d11_1.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <winrt/base.h>

namespace cs::features
{
	class CloudShadows : public ShaderFeature<cloud_shadows_shader::kShaderDefines>
	{
	public:
		using Settings = cloud_shadows::Settings;

		static CloudShadows* GetSingleton();

		std::string_view GetName() const override { return "CloudShadows"; }
		LightingSwitch LightingInput() const noexcept override { return &render::PresetLighting::cloudShadows; }
		std::string_view GetDisplayName() const override { return "Cloud Shadows"; }
		std::string GetCategory() const override { return FeatureCategories::kLighting; }
		std::string GetFeatureSummary() const override
		{
			return "Adds realistic cloud shadows that move across the landscape, creating dynamic lighting changes as clouds pass overhead, enhancing atmospheric immersion.";
		}

		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void Prepass() override;
		void DrawSettings() override;
		bool HasDebugUI() const override;
		void DrawDebug() override;

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		void OnDebugViewSelected(std::uint32_t) noexcept override;

		void WriteSharedData(cs::render::SharedFeatureDataCB& a_feature, cs::render::FO4SharedDataCB&) override;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		CloudShadows() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		static constexpr std::uint32_t kFaceCount = 6;
		static constexpr std::uint32_t kPreviewWidth = 512;
		static constexpr std::uint32_t kPreviewHeight = 256;

		// The engine cube exists only after the renderer targets are created.
		bool EnsureCube(ID3D11DeviceContext* a_context);
		void ClearFace(ID3D11DeviceContext* a_context, std::uint32_t a_face);
		void ClearAllFaces(ID3D11DeviceContext* a_context);
		// Clears once when the weather has no cloud layer to overwrite the last one.
		void ClearWithoutClouds(ID3D11DeviceContext* a_context);

		// Per cloud draw of the sky shader.
		void BindSkyDraw(ID3D11DeviceContext* a_context);
		void BindCubeDepth(ID3D11DeviceContext* a_context);
		bool CaptureCloudDraw(ID3D11DeviceContext* a_context, bool a_skirt);
		void UnbindExtraTarget(ID3D11DeviceContext* a_context);

		void RenderDebugPreview(ID3D11DeviceContext* a_context);
		// Draws the selected fullscreen view over the final scene image.
		void RenderOverlay();
		void BuildOverlayResources(ID3D11Device* a_device);
		// Debug-only per-layer cube, made when the layers view first captures.
		bool EnsureLayerCube();
		void RefreshLegend();
		// Unit direction to the drawn sun disc in w=1, else zero.
		void UpdateOverlayConstants(ID3D11DeviceContext* a_context);
		FeatureDebugTexture GetOcclusionDebugTexture() const;

		settings::LiveSettings<cloud_shadows::kSchema> _live;
		const Settings& _settings = _live.Get();

		// Render thread only.
		winrt::com_ptr<ID3D11Texture2D> _cube;
		winrt::com_ptr<ID3D11ShaderResourceView> _cubeSRV;
		std::array<winrt::com_ptr<ID3D11RenderTargetView>, kFaceCount> _faceRTV;
		const ID3D11Texture2D* _engineCube = nullptr;
		// The occlusion is bound only while this reports it current.
		CloudCaptureWindow _captureWindow{ .framesPerCube = cs::engine::kSkyReflectionCubeFramesPerCube };
		winrt::com_ptr<ID3D11BlendState> _blend;
		std::uint64_t _clearedSerial = 0;
		bool _clearedWithoutClouds = false;
		bool _resourceFailureLogged = false;

		cs::render::RgbaPreview _preview;
		winrt::com_ptr<ID3D11ComputeShader> _previewCS;
		// 0 off, 1 sky overlay, 2 shadow term, 3 cloud layers; view 1 is the preview.
		std::uint32_t OverlayMode() const noexcept { return GetDebugView() > 1 ? GetDebugView() - 1 : 0; }
		cs::render::FullscreenPass _overlayPass;
		std::array<winrt::com_ptr<ID3D11PixelShader>, 3> _overlayPS;
		winrt::com_ptr<ID3D11BlendState> _overlayBlend;
		winrt::com_ptr<ID3D11Buffer> _overlayConstants;

		// Render thread only.
		winrt::com_ptr<ID3D11Texture2D> _layerCube;
		winrt::com_ptr<ID3D11ShaderResourceView> _layerCubeSRV;
		std::array<winrt::com_ptr<ID3D11RenderTargetView>, kFaceCount> _layerFaceRTV;
		winrt::com_ptr<ID3D11BlendState> _layerBlend;
		std::uint64_t _layerClearedSerial = 0;
		std::uint32_t _legendFrame = 0;
		std::atomic_bool _logLegend{ false };

		struct LegendRow
		{
			std::uint32_t slot = 0;
			std::string name;
			std::string texture;
			float alpha = 0.0f;
			std::array<float, 3> color{};
			bool skirt = false;
		};
		mutable std::mutex _legendMutex;
		std::vector<LegendRow> _legend;
		std::atomic_bool _overlayReady{ false };

		struct Counters
		{
			std::atomic<std::uint64_t> cloudDraws{ 0 };
			std::atomic<std::uint64_t> facesCleared{ 0 };
			std::atomic<std::uint64_t> noCloudClears{ 0 };
			std::atomic<std::uint64_t> framesBound{ 0 };
			std::atomic<std::uint64_t> worldCloudDraws{ 0 };
			std::atomic<std::uint64_t> extraTargetsUnbound{ 0 };
			std::atomic<std::uint64_t> skippedNoCube{ 0 };
			std::atomic<std::uint64_t> skippedNoDepth{ 0 };
			std::atomic<std::uint64_t> horizonFillSkipped{ 0 };
			std::atomic<std::uint64_t> overlayFrames{ 0 };
			std::atomic<std::uint64_t> overlaySkipped{ 0 };
			std::atomic<std::uint64_t> layerDraws{ 0 };
			std::atomic<std::uint32_t> cubeSize{ 0 };
			std::atomic<std::uint32_t> cubeMips{ 0 };
		} _counters;
	};
}
