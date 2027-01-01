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
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <DirectXMath.h>
#include <winrt/base.h>

namespace cs::features::light_limit_fix
{
	struct ContactLight;
}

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
		std::string GetFeatureSummary() const override { return "Small, sharp shadows where things touch."; }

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
		// Mirrors BendSettings in RaymarchCS.hlsl.
		struct BendSettings
		{
			float SurfaceThickness;
			float BilinearThreshold;
			float ShadowContrast;
			// FO4: upstream's Enable is unread by HLSL; padding keeps the layout.
			std::uint32_t pad;
			std::uint32_t SampleCount;
			std::uint32_t pad0[3];
		};
		static_assert(sizeof(BendSettings) == 32);
		struct alignas(16) RaymarchCB
		{
			float LightCoordinate[4];
			int WaveOffset[2];
			float FarDepthValue;
			float NearDepthValue;
			float InvDepthTextureSize[2];
			float DynamicRes[2];
			BendSettings settings;
		};
		static_assert(sizeof(RaymarchCB) == 80);
		static_assert(offsetof(RaymarchCB, settings) == 48);

		static constexpr std::uint32_t kMaxContactLights = 64;
		// Mirrors cbuffer LocalContactCB in LocalContactCS.hlsl.
		struct alignas(16) LocalContactCB
		{
			struct Light
			{
				DirectX::XMFLOAT3 Position;
				float InvRange;
				float Intensity;
				float Strength;
				float Reach;
				float pad;
			};
			float FullSize[2];
			float OutputSize[2];
			float Strength;
			std::uint32_t LightCount;
			std::uint32_t pad[2];
			Light Lights[kMaxContactLights];
		};
		static_assert(sizeof(LocalContactCB) == 32 + 32 * kMaxContactLights);

		struct AsyncComputeShader
		{
			std::shared_ptr<engine::ShaderVariantCompilationHandle> pending;
			winrt::com_ptr<ID3D11ComputeShader> shader;
		};

		ScreenSpaceShadows() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		void OnPreDeferredLights();
		static void FillContactLights(LocalContactCB& a_data, std::span<const light_limit_fix::ContactLight> a_lights);
		void DrawLocalContactShadows();
		void BindShadowMask(ID3D11DeviceContext* a_context);
		void BindLocalContact(ID3D11DeviceContext* a_context) const;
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
		void CreateShadowTextures(std::uint32_t a_width, std::uint32_t a_height);
		std::uint32_t GetScaledSampleCount() const;
		ID3D11ComputeShader* GetComputeRaymarch();
		void RequestShader(AsyncComputeShader& a_shader, std::string a_name, const wchar_t* a_path,
			std::vector<std::pair<std::string, std::string>> a_defines);
		// Publishes a finished compile; the previous shader stays until then.
		static ID3D11ComputeShader* AcquireShader(AsyncComputeShader& a_shader);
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
		std::shared_ptr<engine::ShaderVariantCompilationCache> _compiler;
		AsyncComputeShader _raymarch;
		AsyncComputeShader _localContactTrace;
		AsyncComputeShader _localContactBlur;
		bool _localContactRequested = false;
		std::unique_ptr<cs::buffer::ConstantBuffer> _localContactCB;
		std::unique_ptr<cs::buffer::Texture2D> _localContactTraceTexture;
		std::unique_ptr<cs::buffer::Texture2D> _localContactTexture;
		// False unbinds t46, which turns the receivers off.
		std::atomic_bool _localContactDrawn{ false };
		std::atomic_uint32_t _localContactLights{ 0 };
		winrt::com_ptr<ID3D11ShaderResourceView> _whiteFallbackSRV;
		std::uint32_t _allocWidth = 0;
		std::uint32_t _allocHeight = 0;
		std::uint32_t _requestedSampleCount = 0;
	};
}
