#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/Engine.h"
#include "Render/Extent.h"
#include "Render/LightingRenderPasses.h"
#include "Render/PrepassExtraTargets.h"
#include "ShaderDefines.h"
#include "SubsurfaceScatteringConstants.h"
#include "SubsurfaceScatteringSettings.h"
#include "Utils/CSBuffer.h"

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <span>
#include <winrt/base.h>

namespace cs::features
{
	// Replaces the stock skin blur with upstream's separable or Burley blur.
	class SubsurfaceScattering :
		public ShaderFeature<subsurface_scattering_shader::kShaderDefines>
	{
	public:
		static SubsurfaceScattering* GetSingleton();
		std::string_view GetName() const override { return "SubsurfaceScattering"; }
		std::string_view GetDisplayName() const override { return "Subsurface Scattering"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override { return "Screen-space subsurface scattering for skin."; }
		LightingSwitch LightingInput() const noexcept override { return &render::PresetLighting::skin; }
		void OnEnabledChanged(bool a_enabled) noexcept override
		{
			if (!a_enabled)
				RestoreNativeControls();
		}
		void Load() override;
		void OnDataLoaded() override;
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) override;
		void OnRuntimeQuarantined(std::string_view, std::string_view) noexcept override { RestoreNativeControls(); }
		void DrawSettings() override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink&) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		using Settings = subsurface_scattering::Settings;

	private:
		using Texture = std::unique_ptr<cs::buffer::Texture2D>;

		struct alignas(16) ConsumerCB
		{
			std::uint32_t Produced{}, NativeDisabled{}, pad[2]{};
			bool operator==(const ConsumerCB&) const = default;
		};
		static_assert(sizeof(ConsumerCB) == 16);

		// Upstream-shaped mask, normal and albedo inputs plus blur intermediates.
		struct Resources
		{
			Texture mask, normal, albedo, diffuseNoAlbedo, horizontal;
			UINT width{}, height{};
			DXGI_FORMAT format{};
		};

		// Native values restored when the feature is disabled.
		struct NativeSnapshot
		{
			bool screenSpaceSubsurfaceScattering{}, characterLight{};
			float rim{}, fill{};
		};

		enum class Preview : std::uint8_t
		{
			kNone,
			kMask,
			kDiffuse
		};

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		bool CompileShaders();
		bool EnsureResources(ID3D11Texture2D* a_target);
		void UpdateKernels();
		void UpdateConstants(const cs::engine::WorldCameraRecord&, const cs::render::PixelRect& a_rect);
		cs::render::PixelRect ResolveSkinRect();
		// Accumulation workers may collect bounds, but only the render thread
		// can inspect the current lighting settings and shader pointers.
		bool CanCollectBounds() const noexcept { return IsEnabled() && !_unsupported && !_failed; }
		bool CanRun() const noexcept { return CanCollectBounds() && (_diffusion || !Lighting().skin.value_or(false)); }
		bool SkinDrawnThisFrame() const noexcept { return _skinFrame.load(std::memory_order_relaxed) == cs::engine::GetFrameCount(); }
		void ApplyNativeControls();
		void RestoreNativeControls() noexcept;
		void OnPreDeferredComposite();
		void OnPreSecondDeferredComposite();
		static void OnLightingRenderPasses(const cs::engine::LightingRenderPassesCall&, const RE::BSShaderProperty::RenderPassArray*) noexcept;
		void UpdateConsumer(bool a_produced);
		FeatureDebugTexture GetDebugTexture(Preview a_view) const;

		settings::LiveSettings<subsurface_scattering::kSchema> _live;
		const Settings& _settings = _live.Get();
		Resources _textures;
		subsurface_scattering::Constants _data{};
		// Accumulation threads append world skin bounds; the render thread drains them.
		struct SkinBound
		{
			DirectX::XMFLOAT3 center;
			float radius;
		};
		static constexpr std::uint32_t kMaxSkinBounds = 512;
		std::array<SkinBound, kMaxSkinBounds> _skinBounds{};
		std::atomic_uint32_t _skinBoundCount{ 0 };
		std::atomic_bool _skinFullScreen{ false };
		cs::render::PixelRect _skinRect;
		std::array<float, 12> _kernelKey{};
		bool _kernelsBuilt = false;
		std::unique_ptr<cs::buffer::ConstantBuffer> _constants, _consumer, _layers;
		std::optional<cs::engine::PrepassExtraTargetId> _profileTarget;
		std::optional<ConsumerCB> _consumerData;
		winrt::com_ptr<ID3D11ComputeShader> _prepare, _extract, _extractBurley, _horizontal, _vertical, _burley, _diffusion;
		std::optional<NativeSnapshot> _native;
		std::atomic_bool _resourcesReady{ false }, _failed{ false };
		std::atomic_bool _unsupported{ false }, _produced{ false };
		Preview SelectedPreview() const noexcept { return static_cast<Preview>(GetDebugView()); }
		std::atomic_bool _nativeApplied{ false };
		std::atomic_uint32_t _dispatches{ 0 }, _skippedFrames{ 0 };
		std::atomic_uint32_t _skinFrame{ UINT32_MAX }, _skinRectPixels{ 0 };
		std::atomic<std::uint8_t> _lastMode{ 0 };
	};
}
