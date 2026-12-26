#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/Extent.h"
#include "Render/ShaderVariantCompilation.h"
#include "ScreenSpaceShadowsSettings.h"
#include "ShaderDefines.h"
#include "Utils/CSBuffer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

#include <winrt/base.h>

namespace cs::features
{
	class ScreenSpaceShadows : public ShaderFeature<sss::kShaderDefines>
	{
	public:
		static ScreenSpaceShadows* GetSingleton();

		std::string_view GetName() const override { return "ScreenSpaceShadows"; }
		LightingSwitch LightingInput() const noexcept override { return &render::PresetLighting::shadows; }
		std::string_view GetDisplayName() const override { return "Screen Space Shadows"; }
		std::string GetCategory() const override { return FeatureCategories::kLighting; }
		std::string GetFeatureSummary() const override { return "Detailed screen-space contact shadows."; }

		void Load() override;
		void Prepass() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void DrawSettings() override;
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;

		using Settings = sss_settings::Settings;

	private:
		struct alignas(16) RaymarchCB
		{
			float LightCoordinate[4];
			int WaveOffset[2];
			float FarDepthValue;
			float NearDepthValue;
			float InvDepthTextureSize[2];
			float DynamicRes[2];
			Settings settings;
		};
		static_assert(sizeof(RaymarchCB) == 80);
		static_assert(offsetof(RaymarchCB, settings) == 48);

		ScreenSpaceShadows() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		void OnPreDeferredLights();
		void BindShadowMask(ID3D11DeviceContext* a_context);
		bool EnsureResources();
		void PublishRequiredMaskExtent(render::Extent a_required);
		bool TryGetMaskExtents(
			render::Extent& a_required,
			render::Extent& a_allocation) const;
		render::Extent PrepareFallback(ID3D11Device* a_device);
		bool EnsureWhiteFallback(
			ID3D11Device* a_device,
			render::Extent a_required,
			render::Extent a_allocation);
		bool CreateWhiteFallback(
			ID3D11Device* a_device,
			render::Extent a_allocation);
		void CreateMaskTexture(std::uint32_t a_width, std::uint32_t a_height);
		std::uint32_t GetScaledSampleCount() const;
		ID3D11ComputeShader* GetComputeRaymarch();
		FeatureDebugTexture GetShadowMaskDebugTexture() const;

		settings::LiveSettings<sss_settings::kSchema> _live;
		const Settings& _settings = _live.Get();
		std::atomic_bool _resourcesReady{ false };
		std::atomic_bool _whiteFallbackReady{ false };
		std::atomic_uint32_t _dispatchedLastFrame{ 0 };
		std::atomic_bool _maskBound{ false };
		std::atomic<float> _sunX{ 0.0f };
		std::atomic<float> _sunY{ 0.0f };
		std::atomic<float> _sunZ{ 0.0f };
		std::atomic<float> _lightX{ 0.0f };
		std::atomic<float> _lightY{ 0.0f };
		std::atomic<float> _clipW{ 0.0f };
		std::atomic_uint32_t _requiredMaskWidthTelemetry{ 0 };
		std::atomic_uint32_t _requiredMaskHeightTelemetry{ 0 };
		std::atomic_uint32_t _whiteFallbackWidthTelemetry{ 0 };
		std::atomic_uint32_t _whiteFallbackHeightTelemetry{ 0 };
		std::atomic_uint64_t _whiteFallbackAllocationAttempts{ 0 };
		std::atomic_uint64_t _whiteFallbackAllocationFailures{ 0 };
		std::atomic_bool _whiteFallbackFailureLatchedTelemetry{ false };
		bool _resourceInitFailed = false;
		bool _realMaskReadyForDraw = false;
		ID3D11Device* _deviceIdentity = nullptr;
		render::Extent _requiredMaskExtent;
		render::Extent _whiteFallbackExtent;
		// Latched until the allocation extent or the device changes.
		std::optional<render::Extent> _whiteFallbackFailedExtent;

		std::unique_ptr<cs::buffer::ConstantBuffer> _raymarchCB;
		std::unique_ptr<cs::buffer::Texture2D> _maskTexture;
		winrt::com_ptr<ID3D11SamplerState> _pointBorderSampler;
		std::shared_ptr<engine::ShaderVariantCompilationCache> _raymarchCompiler;
		std::shared_ptr<engine::ShaderVariantCompilationHandle> _raymarchPending;
		winrt::com_ptr<ID3D11ComputeShader> _raymarchCS;
		winrt::com_ptr<ID3D11ShaderResourceView> _whiteFallbackSRV;
		std::uint32_t _allocWidth = 0;
		std::uint32_t _allocHeight = 0;
		std::uint32_t _requestedSampleCount = 0;
	};
}
