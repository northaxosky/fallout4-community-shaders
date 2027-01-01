#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/FrameState.h"
#include "Render/Occlusion/PrecipitationOcclusion.h"
#include "Render/ShadowCascades.h"
#include "Render/SharedFeatureData.h"
#include "Render/SunShadowLights.h"
#include "ShaderDefines.h"
#include "SkylightingSettings.h"
#include "Utils/CSBuffer.h"

#include <DirectXMath.h>
#include <d3d11.h>

#include <array>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <winrt/base.h>

namespace cs::features
{
	class Skylighting : public ShaderFeature<skylighting_shader::kShaderDefines>
	{
	public:
		using Settings = skylighting::Settings;

		static Skylighting* GetSingleton();

		std::string_view GetName() const override { return "Skylighting"; }
		LightingSwitch LightingInput() const noexcept override { return &render::PresetLighting::skylighting; }
		std::string_view GetDisplayName() const override { return "Skylighting"; }
		std::string GetCategory() const override { return FeatureCategories::kLighting; }
		std::string GetFeatureSummary() const override
		{
			return "Darkens places the sky can't reach, such as under roofs and trees.";
		}

		void Load() override;
		void OnDataLoaded() override;
		void OnRuntimeQuarantined(std::string_view a_phase, std::string_view a_reason) noexcept override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void Prepass() override;
		// A disabled stretch leaves stale history to reset.
		void OnEnabledChanged(bool a_enabled) noexcept override
		{
			if (a_enabled)
				QueueReset(kResetEnable);
		}
		void DrawSettings() override;
		bool HasDebugUI() const override { return true; }
		void DrawDebug() override;
		// Render thread. b6 ZenithValid tells when it holds a capture.
		[[nodiscard]] ID3D11ShaderResourceView* GetZenithDepthSRV() const noexcept { return _zenithMap.Target().depthSRV; }

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		FullscreenDebugData GetFullscreenDebugData() const noexcept override;

		// Packs b6; repeated packs within a frame must not advance the grid again.
		void WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4) override;

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		Skylighting() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Captures the occlusion map from a random zenith direction after stock.
		void RenderOcclusion();
		enum class CaptureState : std::uint8_t
		{
			kCaptured,
			kInterior,
			kDisabled,
			kTargets,
			kFailed
		};
		CaptureState CaptureFrame();
		CaptureState CaptureReadiness() const;
		void CreateResources(ID3D11Device* a_device);
		void CreateOcclusionResources(ID3D11Device* a_device);
		void CreateProbeResources(ID3D11Device* a_device);
		// The five probe volumes exist together or not at all.
		[[nodiscard]] bool EnsureProbeVolumes();
		void ReleaseProbeVolumes();
		void CreateDebugResources();
		FeatureDebugTexture GetOcclusionDebugTexture() const;
		void LogCaptureSummary(CaptureState a_state, spdlog::level::level_enum a_level = spdlog::level::info);

		// Host reset bits accumulate with feature-local reasons above them.
		static constexpr cs::render::ResetMask kResetRebuild = 1 << 6;
		static constexpr cs::render::ResetMask kResetEnable = 1 << 7;
		void QueueReset(cs::render::ResetMask a_reasons) noexcept { _queuedReset.fetch_or(a_reasons, std::memory_order_acq_rel); }

		// Full rate until each quadrant settles, then every Nth frame in one cell.
		class CaptureCadence
		{
		public:
			// The R8 sample count saturates here; probes become a moving average.
			static constexpr std::uint32_t kSettledCaptures = 255;
			// Two cells, so an eye on a cell boundary cannot keep resetting it.
			static constexpr float kMovedCells = 2.0f;

			[[nodiscard]] bool ShouldCapture(const DirectX::XMFLOAT3& a_cell, std::uint32_t a_stillInterval) noexcept;
			// A jittered capture names its quadrant; a zenith capture names none.
			void OnCaptured(std::optional<std::uint32_t> a_quadrant) noexcept;
			void Invalidate() noexcept;
			[[nodiscard]] bool Settled() const noexcept;

		private:
			std::array<std::uint32_t, 4> _quadrantCaptures{};
			DirectX::XMFLOAT3 _cell{};
			bool _hasCell = false;
			std::uint32_t _framesSinceCapture = 0;
		};
		void ApplyQueuedReset();
		void ResetSkylighting(ID3D11DeviceContext* a_context);
		// Zenith depth is a DSV in capture; coverage is a UAV in the update.
		static void UnbindCoverage(ID3D11DeviceContext* a_context);
		static void UnbindProbes(ID3D11DeviceContext* a_context);

		enum class ProbeState : std::uint8_t
		{
			kPending,
			kDispatched,
			kNotFullSky,
			kNoOcclusion,
			kNoGrid,
			kDisabled
		};
		// Null views bind null: no cascades, so every probe reads lit.
		struct ProbeCascades
		{
			ID3D11ShaderResourceView* array = nullptr;
			ID3D11ShaderResourceView* lights = nullptr;
		};
		// The one probe update per frame: after the sun pass, else after the lights.
		void UpdateProbes(const ProbeCascades& a_cascades);
		void DispatchProbeUpdate(ID3D11DeviceContext* a_context, const ProbeCascades& a_cascades);

		enum class CascadeSkip : std::uint8_t
		{
			kNone,
			kUnavailable,
			kNotFullSky,
			kSunCascades,
			kSource,
			kDisabled
		};
		// After the sun's Render(7); updates against the live cascades it describes.
		void OnSunShadowRender();
		CascadeSkip AcquireSunCascades(ProbeCascades& a_cascades);
		void RenderDebug(ID3D11DeviceContext* a_context);
		// Healthy with probe volumes, whether or not the feature is enabled.
		ID3D11ShaderResourceView* GetBindableProbeArraySRV() const noexcept;
		enum class Consumer : std::uint8_t
		{
			kPrepass,
			kWater,
			kEffect,
			kComposite,
			kLight,
			kTiled
		};
		static std::optional<Consumer> ConsumerFor(cs::engine::ShaderInjectionTarget a_target) noexcept;
		// Probes, coverage and zenith depth, the G-buffer views, shadow visibility.
		void BindConsumer(ID3D11DeviceContext* a_context, Consumer a_consumer);

		enum class DebugVisualization : std::uint32_t
		{
			kOff,
			kDiffuse,
			kUp
		};

		settings::LiveSettings<skylighting::kSchema> _live;
		const Settings& _settings = _live.Get();

		cs::engine::OcclusionDepthMap _occlusionMap;
		// Top-down depth: which probes share a receiver's side of a roof.
		cs::engine::OcclusionDepthMap _zenithMap;
		// View 1 is the occlusion depth preview; the probe views follow it.
		DebugVisualization Visualization() const noexcept { return static_cast<DebugVisualization>(GetDebugView() > 1 ? GetDebugView() - 1 : 0); }

		static constexpr std::array<std::uint32_t, 3> kProbeArrayDims{ 256, 256, 128 };
		std::unique_ptr<cs::buffer::Texture3D> _texProbeArray;
		std::unique_ptr<cs::buffer::Texture3D> _texAccumFramesArray;
		std::unique_ptr<cs::buffer::Texture3D> _texProbeCoverage;
		std::unique_ptr<cs::buffer::Texture3D> _texShadowBitmask;
		std::unique_ptr<cs::buffer::Texture3D> _texShadowVisibility;
		static constexpr std::uint32_t kReleaseInteriorFrames = 60;
		static constexpr std::uint32_t kProbeVolumeRetryFrames = 300;
		std::uint32_t _interiorFrames = 0;
		std::optional<std::uint32_t> _probeVolumesFailFrame;
		winrt::com_ptr<ID3D11SamplerState> _comparisonSampler;
		winrt::com_ptr<ID3D11ComputeShader> _probeUpdateCompute;
		std::atomic_bool _probesReady{ false };

		std::array<winrt::com_ptr<ID3D11ComputeShader>, 2> _debugCompute;
		bool _debugFrameReady = false;

		std::atomic<cs::render::ResetMask> _queuedReset{ 0 };
		bool _summaryPending = false;

		// misc parameters
		float occlusionDistance = 10000.f;
		// Slack below the grid for eye movement between grid update and render.
		static constexpr float OCCLUSION_BELOW_GRID_MARGIN = 512.f;
		static constexpr float MIN_OCCLUDER_RADIUS = 32.0f;
		// Every 7th capture looks straight down; coprime with the 4 quadrants.
		static constexpr std::uint32_t kZenithInterval = 7;
		static constexpr float kZenithExtent = 4096.f;
		// Matches Skylighting::COVERAGE_UNKNOWN in Skylighting.hlsli.
		static constexpr std::uint32_t kCoverageUnknown = 2;

		// cached variables
		// World height of the probe grid's bottom layer, from the snapped grid origin.
		float probeGridBottomZ = -FLT_MAX;
		DirectX::XMFLOAT4X4 OcclusionTransform{};
		// SH basis of the occlusion direction times 4 pi; evaluated once per capture.
		DirectX::XMFLOAT4 OcclusionSHBasis4Pi{};
		std::uint32_t frameCount = 0;
		DirectX::XMFLOAT4X4 ZenithTransform{};
		DirectX::XMFLOAT3 _zenithAnchor{};
		bool _zenithFrame = false;
		CaptureCadence _cadence;
		// This frame's capture is a jittered one the probe update may accumulate.
		bool _accumulateCapture = false;
		// The anchor is only current at the next in-world pack.
		bool _zenithPending = false;
		// The probe update needs a published matrix; the first capture can fail.
		bool _hasOcclusion = false;

		// Render thread only; the frame stamp makes repeated packs reuse one advance.
		struct GridState
		{
			std::uint32_t frame = UINT32_MAX;
			DirectX::XMFLOAT3 prevCellID{};
			DirectX::XMFLOAT3 cellID{};
			render::SkylightingSettings block{};
		} _grid;

		// A CaptureTimings slot, reported as ms per capture over a summary window.
		struct CaptureTimer
		{
			std::string_view key;
			std::atomic<cs::engine::CaptureClock::rep> cs::engine::CaptureTimings::* slot;
		};
		using Timings = cs::engine::CaptureTimings;
		static constexpr std::array kCaptureTimers{
			CaptureTimer{ "ms_capture", &Timings::capture },
			CaptureTimer{ "ms_gather", &Timings::gather },
			CaptureTimer{ "ms_accumulate", &Timings::accumulate },
			CaptureTimer{ "ms_render", &Timings::render },
			CaptureTimer{ "ms_passes", &Timings::passes },
			CaptureTimer{ "ms_batch", &Timings::batch },
			CaptureTimer{ "ms_cull", &Timings::cull },
			CaptureTimer{ "ms_feed", &Timings::feed },
			// Syncs run every frame; the window divides their total by its captures.
			CaptureTimer{ "ms_sync", &Timings::sync }
		};

		// Counters are atomic for telemetry; the window state is render-thread only.
		struct CaptureCounters
		{
			std::atomic<std::uint64_t> captures{ 0 };
			std::atomic<std::uint64_t> zenithCaptures{ 0 };
			// Frames the cadence skipped while the probes were settled.
			std::atomic<std::uint64_t> skippedSettled{ 0 };
			std::atomic_bool settled{ false };
			// Render thread writes; set once an anchor latches a zenith capture.
			std::atomic_bool zenithValid{ false };
			std::atomic<std::uint64_t> skippedInterior{ 0 };
			std::atomic<std::uint64_t> skippedDisabled{ 0 };
			std::atomic<std::uint64_t> skippedTargets{ 0 };
			std::atomic<std::uint64_t> failed{ 0 };
			std::atomic<float> cpuMsAverage{ 0.0f };
			std::atomic<float> cpuMsMax{ 0.0f };
			std::array<std::atomic<float>, kCaptureTimers.size()> timerMs{};
			std::atomic<float> setupTeardownMs{ 0 };
			std::atomic_bool stockTargetRestored{ true };
		} _counters;
		struct ProbeCounters
		{
			std::atomic<std::uint64_t> dispatches{ 0 };
			std::atomic<std::uint64_t> skippedNotFullSky{ 0 };
			std::atomic<std::uint64_t> skippedNoOcclusion{ 0 };
			std::atomic<std::uint64_t> skippedNoGrid{ 0 };
			std::atomic<std::uint64_t> resets{ 0 };
			std::atomic<std::uint64_t> resetsLoad{ 0 };
			std::atomic<std::uint64_t> resetsRebuild{ 0 };
			std::atomic<std::uint64_t> resetsEnable{ 0 };
			std::atomic<std::uint64_t> resetsTeleport{ 0 };
			std::atomic<std::uint64_t> debugFrames{ 0 };
			std::atomic<std::uint64_t> prepassDraws{ 0 };
			std::atomic<std::uint64_t> waterDraws{ 0 };
			std::atomic<std::uint64_t> effectDraws{ 0 };
			std::atomic<std::uint64_t> compositeDraws{ 0 };
			// Every raster light draw and tiled dispatch, not only the ambient ones.
			std::atomic<std::uint64_t> lightDraws{ 0 };
			std::atomic<std::uint64_t> tiledDispatches{ 0 };
			// Raster light draws that carried the probe shadow visibility.
			std::atomic<std::uint64_t> shadowVisDraws{ 0 };
			std::atomic<float> gpuMs{ 0.0f };
			// Latest frame: cell id, array origin, valid margin.
			std::array<std::atomic<std::int32_t>, 9> grid{};
		} _probeCounters;
		// Frames the update sampled live cascades; a skip binds none.
		struct CascadeCounters
		{
			std::atomic<std::uint64_t> liveFrames{ 0 };
			std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(CascadeSkip::kDisabled) + 1> skipped{};
			std::array<std::atomic<std::uint64_t>, cs::engine::kSunCascadeStatusCount> statusSkipped{};
			std::atomic<std::uint32_t> count{ 0 };
			std::array<std::atomic<float>, cs::engine::kMaxSunCascades> splitEnd{};
			std::atomic<float> overlap{ 0.0f };
		} _cascadeCounters;
		cs::engine::SunCascadeStatus _sunStatus = cs::engine::SunCascadeStatus::kOk;
		std::string_view _loggedCascadeSkip = "none";
		bool _loggedCascadeDesc = false;
		double _windowCpuMsSum = 0.0;
		float _windowCpuMsMax = 0.0f;
		std::uint32_t _windowCaptures = 0;
		std::array<cs::engine::CaptureClock::rep, kCaptureTimers.size()> _timerSnapshots{};
		std::uint64_t _anchorFrames = 0;
		CaptureState _loggedState = CaptureState::kDisabled;
		ProbeState _probeState = ProbeState::kPending;
		// Render thread only; the frame whose probe update was already evaluated.
		std::uint32_t _probeUpdateFrame = UINT32_MAX;
		bool _loggedFirstCapture = false;
		bool _loggedTargetFailure = false;
	};
}
