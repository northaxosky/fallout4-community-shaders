#include "Render/TemporalPipeline.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <format>
#include <mutex>
#include <numbers>
#include <utility>

#include "AntiLag2Latency.h"
#include "Feature.h"
#include "FrameGeneration.h"
#include "HDRDisplay.h"
#include "Log.h"
#include "NvapiReflexLatency.h"
#include "PresentationProviders.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/EngineCallSite.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameLimiter.h"
#include "Render/InteropBridge.h"
#include "Render/PresentationHost.h"
#include "Render/RendererContext.h"
#include "Render/TemporalPresentation.h"
#include "Render/TemporalRenderer.h"
#include "RenderDoc.h"
#include "Streamline.h"
#include "StreamlineInterop.h"
#include "SuperResolutionProviders.h"
#include "Upscaling.h"

namespace cs::render::temporal
{
	namespace
	{
		struct SuperResolutionAdmission
		{
			std::array<bool, static_cast<std::size_t>(SuperResolutionMethod::kCount)> methods{};
			std::string detail;
		};

		template <class Initialize>
		[[nodiscard]] SuperResolutionAdmission AdmitSuperResolution(
			const RequestedTopology& a_request,
			Initialize&& a_initialize)
		{
			SuperResolutionAdmission admission;
			if (!a_request.upscalingEligible)
				return admission;

			for (std::size_t index = 0; index < admission.methods.size(); ++index) {
				const auto method = static_cast<SuperResolutionMethod>(index);
				if (!IsExternalUpscaler(method)) {
					admission.methods[index] = true;
					continue;
				}
				const auto result = a_initialize(method);
				admission.methods[index] = result.Succeeded();
				if (method == a_request.superResolution && !result.Succeeded()) {
					admission.detail = std::format(
						"Requested super resolution is unavailable: {} (SDK {}). Native TAA remains active for this startup.",
						result.message, result.sdkResult);
				}
			}
			return admission;
		}
	}

	FrameGenerationCamera
	BuildFrameGenerationCamera(const std::optional<engine::WorldCameraRecord>& a_snapshot,
		std::uint32_t a_outputWidth,
		std::uint32_t a_outputHeight) noexcept
	{
		FrameGenerationCamera camera;
		if (!a_snapshot) {
			return camera;
		}

		DirectX::XMFLOAT4X4 current, previous;
		DirectX::XMStoreFloat4x4(&current, DirectX::XMMatrixTranspose(DirectX::XMLoadFloat4x4(&a_snapshot->ViewProjectionUnjittered)));
		DirectX::XMStoreFloat4x4(&previous, DirectX::XMMatrixTranspose(DirectX::XMLoadFloat4x4(&a_snapshot->PreviousViewProjectionUnjittered)));
		std::memcpy(camera.currentWorldToClip, &current, sizeof(current));
		std::memcpy(camera.previousWorldToClip, &previous, sizeof(previous));
		const auto basis = engine::GetCameraWorldBasis(*a_snapshot);
		const auto position = engine::CameraWorldOrigin(*a_snapshot);
		const auto previousPosition =
			engine::CameraPreviousWorldOrigin(*a_snapshot);
		std::memcpy(camera.right, &basis.right, sizeof(camera.right));
		std::memcpy(camera.up, &basis.up, sizeof(camera.up));
		std::memcpy(camera.forward, &basis.forward, sizeof(camera.forward));
		std::memcpy(camera.position, &position, sizeof(camera.position));
		std::memcpy(camera.previousPosition, &previousPosition,
			sizeof(camera.previousPosition));
		const auto depth = engine::GetCameraDepthParameters(*a_snapshot);
		camera.nearPlane = depth.y;
		camera.farPlane = depth.x;
		camera.verticalFov = engine::VerticalFieldOfViewFromWorldToClip(
			reinterpret_cast<const DirectX::XMFLOAT4*>(&current));
		camera.aspectRatio = a_outputHeight ? static_cast<float>(a_outputWidth) /
		                                          static_cast<float>(a_outputHeight) :
		                                      0.0f;
		camera.engineFrame = a_snapshot->frameCount;
		camera.valid = camera.verticalFov > 0.0f && camera.nearPlane > 0.0f &&
		               camera.farPlane > camera.nearPlane;
		return camera;
	}
}  // namespace cs::render::temporal

namespace cs::render
{
	namespace
	{
		constexpr engine::CallSiteAnchor kMainLoopMessageLoopCall{
			.name = "Main::MainLoop -> Main::WindowsMessageLoop",
			.function = RE::ID::Main::Run,
			.offset = { 0x1E, 0x4E, 0x2E },
			.target = RE::ID::Main::Run_WindowsMessageLoop
		};

		auto* L = cs::log::Get("cs.render.temporalpipeline");

		struct MainLoop_WindowsMessageLoop
		{
			static void thunk(RE::Main* a_main)
			{
				auto& pipeline = TemporalPipeline::Get();
				pipeline.BeginMainLoopFrame();
				func(a_main);
				pipeline.BeginSimulation();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		double GetRefreshRate(HWND a_window)
		{
			const HMONITOR monitor =
				MonitorFromWindow(a_window, MONITOR_DEFAULTTONEAREST);
			MONITORINFOEXW monitorInfo{};
			monitorInfo.cbSize = sizeof(monitorInfo);
			if (!GetMonitorInfoW(monitor, &monitorInfo)) {
				return 0.0;
			}
			DEVMODEW mode{};
			mode.dmSize = sizeof(mode);
			if (!EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS,
					&mode)) {
				return 0.0;
			}
			return mode.dmDisplayFrequency > 1 ? static_cast<double>(mode.dmDisplayFrequency) : 0.0;
		}

		temporal::FrameGenerationConfiguration
		ToCoreFrameGenerationConfiguration(
			const features::FrameGeneration::Settings& a_settings) noexcept
		{
			return {
				.mode = a_settings.dlssgMode == 1 ? temporal::FrameGenerationMode::kDynamic : temporal::FrameGenerationMode::kFixed,
				.fixedMultiplier =
					a_settings.dlssgFixedMultiplier,
				.dynamicTargetFrameRate =
					a_settings.dlssgDynamicTargetFps
			};
		}

		// Real frames per second that fill the display; zero applies no cap.
		double AutomaticFrameLimit(
			const temporal::EffectiveConfiguration& a_effective, double a_refreshRate) noexcept
		{
			constexpr double kMinimumFps = 60.0;
			constexpr std::uint32_t kFsrMultiplier = 2;
			const auto& configuration = a_effective.frameGenerationConfiguration;
			const bool dlssg = a_effective.frameGeneration == temporal::FrameGenerationMethod::kDLSSG;
			// Dynamic generation follows its own target.
			if (a_refreshRate <= 0.0 || (dlssg && configuration.mode == temporal::FrameGenerationMode::kDynamic)) {
				return 0.0;
			}
			const auto multiplier = dlssg ? configuration.fixedMultiplier : kFsrMultiplier;
			return std::max(a_refreshRate / multiplier, kMinimumFps);
		}

		// The lower of the player's limit and the automatic cap; zero is unlimited.
		std::uint32_t FrameLimitUs(
			const temporal::UpscalingSettings& a_settings, double a_automaticFps) noexcept
		{
			double fps = a_automaticFps;
			if (a_settings.latencyFpsLimitEnabled) {
				const auto range = temporal::kSchema.EditRange(&temporal::UpscalingSettings::latencyFpsLimit);
				const double manual = std::isfinite(a_settings.latencyFpsLimit) ? std::clamp(a_settings.latencyFpsLimit, range.min, range.max) : range.min;
				fps = fps > 0.0 ? std::min(fps, manual) : manual;
			}
			return fps > 0.0 ? static_cast<std::uint32_t>(1'000'000.0 / fps) : 0;
		}

		temporal::LatencyOptions ToLatencyOptions(
			const temporal::UpscalingSettings& a_settings, std::uint32_t a_frameLimitUs) noexcept
		{
			temporal::LatencyOptions options;
			switch (a_settings.latencyReduction) {
			case 1:
				options.mode = temporal::LatencyMode::kLowLatency;
				break;
			case 2:
				options.mode = temporal::LatencyMode::kBoost;
				break;
			default:
				break;
			}
			options.frameLimitUs = a_frameLimitUs;
			options.useMarkers = a_settings.latencyUseMarkers;
			return options;
		}

		bool UsesSharedStreamlineConstants(
			const temporal::EffectiveConfiguration& a_effective) noexcept
		{
			return temporal::IsExternalUpscaler(a_effective.superResolution) &&
			       a_effective.frameGenerationEnabled &&
			       a_effective.frameGeneration != temporal::FrameGenerationMethod::kOff;
		}
	}  // namespace

	struct TemporalPipeline::Impl
	{
		static constexpr std::size_t kTraceCapacity = 64;

		mutable std::mutex mutex;
		TemporalRenderer renderer;
		temporal::UpscalingSettings requestedRenderSettings;
		temporal::UpscalingSettings effectiveRenderSettings;
		bool rendererEligible = false;
		bool frameGenerationQuarantined = false;
		temporal::TopologyState topology;
		temporal::DisplayState display;
		temporal::ResetEpochs resetEpochs;
		temporal::Failure standingFailure;
		// Shadows standingFailure while frame generation is failing.
		temporal::Failure frameFailure;
		// The newest standing failure outranks an earlier per-frame one.
		void SetStandingFailure(temporal::FailureDomain a_domain, std::string a_message)
		{
			standingFailure = { .domain = a_domain, .message = std::move(a_message) };
			frameFailure = {};
		}
		std::atomic<TemporalCreationState> creationState{
			TemporalCreationState::kUnregistered
		};
		std::atomic_bool requestFrozen{ false };
		std::atomic_bool d3d11Ready{ false };
		std::atomic_bool frameGenerationEnabled{ false };
		std::atomic_bool allowFrameGenerationInMenus{ false };
		std::atomic_bool interpolateFrameGenerationUi{ false };
		std::atomic_bool automaticFrameLimit{ false };
		std::atomic_bool vsync{ true };
		std::atomic<double> refreshRate{ 0.0 };
		std::atomic_uint32_t frameLimitUs{ 0 };
		std::atomic_bool frameLimitedByTimer{ false };
		FrameLimiter frameLimiter;
		std::atomic_uint64_t configurationRevision{ 1 };
		temporal::LatencyTimeline latency;
		temporal::WorldFrameClaim worldFrameClaim;
		std::atomic_bool latencyHooksInstalled{ false };
		std::atomic_bool latencyFailureReported{ false };
		std::atomic<DWORD> mainLoopThread{ 0 };
		std::atomic_uint64_t generatedFrames{ 0 };
		std::atomic_bool generatedFrameCountAvailable{ false };
		std::atomic_uint64_t providerPresentedFrames{ 0 };
		std::atomic_bool providerPresentedFrameCountAvailable{ false };
		std::atomic_bool inputsCaptured{ false };
		std::atomic_bool hudlessCapturePending{ false };
		std::atomic_bool alphaConditioned{ false };
		std::atomic_uint64_t conditionedCaptures{ 0 };
		std::atomic_uint64_t rawCaptures{ 0 };
		std::atomic_uint64_t frameGenerationDispatches{ 0 };
		std::atomic_uint64_t frameGenerationFailures{ 0 };
		std::array<temporal::FrameTransaction, 2> frames;
		std::array<std::optional<temporal::FrameGenerationRequest>, 2>
			frozenFrameConstants;
		std::uint32_t currentFrameSlot = 0;
		std::array<TemporalTraceEntry, kTraceCapacity> trace;
		std::uint64_t traceSequence = 0;
		std::size_t traceCount = 0;
		std::atomic_bool detailedTracing{ false };
		FrameGenerationCpuTimingCollector<> frameGenerationCpuTimings;
		features::Streamline streamline;
		features::StreamlineLatency streamlineLatency{ streamline };
		// Declared before the host so it outlives every presenter.
		features::NvapiReflexLatency nvapiReflex;
		features::AntiLag2Latency antiLag2;
		temporal::LatencyRouter latencyRouter{
			{ temporal::LatencyBackend::kReflex, &streamlineLatency },
			{ temporal::LatencyBackend::kReflex, &nvapiReflex },
			{ temporal::LatencyBackend::kAntiLag2, &antiLag2 }
		};
		features::StreamlineSuperResolution dlssProvider{ streamline, temporal::SuperResolutionMethod::kDLSS };
		features::StreamlineSuperResolution fsrProvider{ streamline, temporal::SuperResolutionMethod::kFSR3 };
		features::StreamlineSuperResolution fsr4Provider{ streamline, temporal::SuperResolutionMethod::kFSR4 };
		// The FG method is restart-only, so one provider serves the session.
		std::optional<features::StreamlinePresentation> presentation;
		temporal::IFrameGenerationProvider* activePresentation = nullptr;
		std::string frameGenerationFallback;
		features::StreamlineInterop interop{ streamline };
		// The host's presenter borrows the bridge, so the host is destroyed first.
		InteropBridge bridge;
		PresentationHost host;

		temporal::ISuperResolutionProvider*
		SuperResolutionProvider(temporal::SuperResolutionMethod a_method) noexcept
		{
			switch (a_method) {
			case temporal::SuperResolutionMethod::kFSR3:
				return &fsrProvider;
			case temporal::SuperResolutionMethod::kDLSS:
				return &dlssProvider;
			case temporal::SuperResolutionMethod::kFSR4:
				return &fsr4Provider;
			default:
				return nullptr;
			}
		}

		// The provider whose presenter carries the session, or null with a_reason.
		temporal::IFrameGenerationProvider*
		StartupFrameGeneration(const temporal::RequestedTopology& a_request, std::string& a_reason)
		{
			if (!a_request.StartsFrameGeneration()) {
				return nullptr;
			}
			const auto method = a_request.frameGeneration;
			const std::string name{ temporal::presentation::Name(method) };
			if (!presentation) {
				presentation.emplace(streamline, method);
			}
			auto* provider = &*presentation;
			if (!bridge.IsReady()) {
				a_reason = "The interop bridge is unavailable, so " + name + " frame generation cannot run.";
			} else if (method == temporal::FrameGenerationMethod::kDLSSG &&
					   !latencyHooksInstalled.load(std::memory_order_acquire)) {
				a_reason = "DLSS frame generation needs the latency hooks, which failed to install.";
			} else if (!provider->IsAvailable()) {
				const auto capability = streamline.GetFidelityFXCapabilities().fsr4FrameGeneration;
				const auto dlssg = temporal::presentation::DescribeUnavailableDLSSG(streamline.GetDLSSGCapabilities().unavailableReason);
				if (method == temporal::FrameGenerationMethod::kFSR4 &&
					capability.availability != temporal::CapabilityAvailability::kUnknown && !capability.IsAvailable()) {
					a_reason = "FSR 4 frame generation is unavailable on this GPU: " + temporal::presentation::FidelityFXReason(capability.unavailableReason);
				} else if (method == temporal::FrameGenerationMethod::kDLSSG && !dlssg.action.empty()) {
					a_reason = "DLSS frame generation is unavailable: " + dlssg.reason + " " + dlssg.action;
				} else {
					a_reason = name + " frame generation is unavailable; see the log.";
				}
			} else {
				return provider;
			}
			return nullptr;
		}

		// Caller holds the mutex. The presenter states interruptions every present.
		[[nodiscard]] bool FrameGenerationRunning() const noexcept
		{
			const auto& effective = topology.Effective();
			return effective.frameGeneration != temporal::FrameGenerationMethod::kOff &&
			       effective.frameGenerationEnabled &&
			       frameGenerationEnabled.load(std::memory_order_acquire) &&
			       host.IsFrameGenerationReady() &&
			       !resetEpochs.FrameGenerationInterrupted();
		}

		// Latency hooks can be absent; the engine frame then identifies the frame.
		[[nodiscard]] std::uint64_t RealFrame() const noexcept
		{
			const auto frame = latency.Frame();
			return frame ? frame : cs::engine::GetFrameCount();
		}

		void Trace(TemporalTraceEvent a_event,
			const temporal::FrameTransaction& a_frame,
			HRESULT a_result = S_OK) noexcept
		{
			if (!detailedTracing.load(std::memory_order_relaxed)) {
				return;
			}
			const auto sequence = ++traceSequence;
			trace[(sequence - 1) % trace.size()] = {
				.sequence = sequence,
				.realFrame = a_frame.Identity().realFrame,
				.engineFrame = a_frame.Identity().engineFrame,
				.slot = a_frame.Identity().slot,
				.event = a_event,
				.result = a_result
			};
			traceCount = std::min(traceCount + 1, trace.size());
		}
	};

	TemporalPipeline& TemporalPipeline::Get()
	{
		static auto* instance = new TemporalPipeline();
		return *instance;
	}

	TemporalPipeline::TemporalPipeline() : _impl(std::make_unique<Impl>()) {}

	TemporalPipeline::~TemporalPipeline() = default;

	bool TemporalPipeline::InstallLatencyHooks() noexcept
	{
		if (_impl->latencyHooksInstalled.load(std::memory_order_acquire)) {
			return true;
		}
		try {
			const auto messageLoop = engine::ResolveCallSite(kMainLoopMessageLoopCall);
			if (!messageLoop || !FrameBoundaryInstalled()) {
				PostFailure(temporal::FailureDomain::kEngine,
					std::format(
						"Reflex latency markers are unavailable: {}",
						!messageLoop ? messageLoop.error() : "frame boundary hook is not installed"));
				return false;
			}

			stl::write_thunk_call<MainLoop_WindowsMessageLoop>(*messageLoop);
			_impl->latencyHooksInstalled.store(true, std::memory_order_release);
			L->info("Installed validated normal-loop latency hooks");
			return true;
		} catch (const std::exception& e) {
			PostFailure(temporal::FailureDomain::kEngine,
				std::format("Latency hook installation failed: {}", e.what()));
		} catch (...) {
			PostFailure(temporal::FailureDomain::kEngine,
				"Latency hook installation failed.");
		}
		return false;
	}

	void TemporalPipeline::RegisterCreationRouter()
	{
		auto expected = TemporalCreationState::kUnregistered;
		if (!_impl->creationState.compare_exchange_strong(
				expected, TemporalCreationState::kRegistered,
				std::memory_order_acq_rel)) {
			return;
		}

		RegisterPreSwap([this] {
			if (_impl->latencyHooksInstalled.load(std::memory_order_acquire))
				EndSimulationAndBeginRenderSubmit();
		});

		if (!SetSwapChainCreateHandler(*this)) {
			_impl->creationState.store(TemporalCreationState::kFailed,
				std::memory_order_release);
			PostFailure(temporal::FailureDomain::kConfiguration,
				"The swap-chain replacement route is already owned.");
			L->error(
				"Temporal pipeline could not register the sole swap-chain "
				"creation router");
			return;
		}
		L->info("Temporal pipeline registered the sole swap-chain creation router");
	}

	void TemporalPipeline::FreezeRequest()
	{
		auto* upscaling = features::Upscaling::GetSingleton();
		auto* frameGeneration = features::FrameGeneration::GetSingleton();

		auto* hdrDisplay = features::HDRDisplay::GetSingleton();

		temporal::RequestedTopology requested;
		requested.upscalingEligible = upscaling && upscaling->GetState().IsActive();
		requested.frameGenerationEligible =
			frameGeneration && frameGeneration->GetState().IsActive();
		requested.hdrDisplay = hdrDisplay->GetState().IsActive();
		if (upscaling) {
			_impl->requestedRenderSettings = upscaling->settings;
			requested.superResolution =
				static_cast<temporal::SuperResolutionMethod>(
					upscaling->settings.upscaleMethod);
			requested.superResolutionEnabled =
				requested.superResolution !=
				temporal::SuperResolutionMethod::kNone;
			requested.qualityMode = upscaling->settings.qualityMode;
			requested.streamlineLogLevel = upscaling->settings.streamlineLogLevel;
		}
		if (frameGeneration) {
			requested.frameGeneration =
				static_cast<temporal::FrameGenerationMethod>(
					frameGeneration->settings.frameGenerationMethod);
			requested.frameGenerationEnabled =
				requested.frameGeneration !=
				temporal::FrameGenerationMethod::kOff;
			requested.allowFrameGenerationInMenus =
				frameGeneration->settings.frameGenerationAllowInMenus;
			requested.frameGenerationConfiguration =
				ToCoreFrameGenerationConfiguration(
					frameGeneration->settings);
		}
		requested.revision =
			_impl->configurationRevision.fetch_add(1, std::memory_order_acq_rel);

		bool frozen = false;
		{
			std::scoped_lock lock(_impl->mutex);
			frozen = _impl->topology.Freeze(requested);
		}
		if (!frozen) {
			PostFailure(temporal::FailureDomain::kConfiguration,
				"The temporal request was frozen more than once.");
			return;
		}
		_impl->frameGenerationEnabled.store(requested.frameGenerationEnabled,
			std::memory_order_release);
		_impl->allowFrameGenerationInMenus.store(
			requested.allowFrameGenerationInMenus, std::memory_order_release);
		_impl->interpolateFrameGenerationUi.store(
			frameGeneration && frameGeneration->settings.frameGenerationInterpolateUi,
			std::memory_order_release);
		_impl->automaticFrameLimit.store(
			frameGeneration && frameGeneration->settings.frameLimitMode,
			std::memory_order_release);
		_impl->requestFrozen.store(true, std::memory_order_release);
		_impl->creationState.store(TemporalCreationState::kFrozen,
			std::memory_order_release);
		_impl->rendererEligible = requested.upscalingEligible;
		_impl->effectiveRenderSettings = _impl->requestedRenderSettings;
		_impl->renderer.ApplyConfiguration(_impl->effectiveRenderSettings,
			_impl->rendererEligible);
		if (requested.upscalingEligible || requested.frameGenerationEligible) {
			InstallLatencyHooks();
			_impl->renderer.InstallTemporalHooks();
		}
		L->info("Temporal request frozen: SR={} eligible={}, FG={} eligible={}, HDR={}",
			static_cast<unsigned>(requested.superResolution),
			requested.upscalingEligible,
			static_cast<unsigned>(requested.frameGeneration),
			requested.frameGenerationEligible,
			requested.hdrDisplay);
	}

	void TemporalPipeline::SubmitLiveConfiguration()
	{
		auto* upscaling = features::Upscaling::GetSingleton();
		auto* frameGeneration = features::FrameGeneration::GetSingleton();
		if (!upscaling || !frameGeneration) {
			return;
		}
		const auto revision =
			_impl->configurationRevision.fetch_add(1, std::memory_order_acq_rel);
		_impl->bridge.SuperResolutionPolicy().Retry();
		_impl->host.RetryFrameGeneration();
		std::scoped_lock lock(_impl->mutex);
		// The retried latch makes the last frame failure moot.
		_impl->frameFailure = {};
		_impl->requestedRenderSettings = upscaling->settings;
		const auto superResolution =
			static_cast<temporal::SuperResolutionMethod>(
				upscaling->settings.upscaleMethod);
		_impl->topology.SubmitLive(
			superResolution != temporal::SuperResolutionMethod::kNone,
			superResolution,
			upscaling->settings.qualityMode,
			revision,
			ToCoreFrameGenerationConfiguration(
				frameGeneration->settings));
		_impl->frameGenerationEnabled.store(
			_impl->topology.Effective().frameGenerationEnabled &&
				!_impl->frameGenerationQuarantined,
			std::memory_order_release);
		_impl->allowFrameGenerationInMenus.store(
			frameGeneration->settings.frameGenerationAllowInMenus,
			std::memory_order_release);
		_impl->interpolateFrameGenerationUi.store(
			frameGeneration->settings.frameGenerationInterpolateUi,
			std::memory_order_release);
		_impl->automaticFrameLimit.store(
			frameGeneration->settings.frameLimitMode,
			std::memory_order_release);
	}

	void TemporalPipeline::SetDetailedTracing(bool a_enabled) noexcept
	{
		if (a_enabled == _impl->detailedTracing.load(std::memory_order_acquire)) {
			return;
		}
		if (a_enabled) {
			_impl->frameGenerationCpuTimings.SetEnabled(true);
			_impl->detailedTracing.store(true, std::memory_order_release);
		} else {
			_impl->detailedTracing.store(false, std::memory_order_release);
			_impl->frameGenerationCpuTimings.SetEnabled(false);
			std::scoped_lock lock(_impl->mutex);
			_impl->traceCount = 0;
		}
	}

	bool TemporalPipeline::DetailedTracingEnabled() const noexcept
	{
		return _impl->detailedTracing.load(std::memory_order_acquire);
	}

	void TemporalPipeline::ApplyPendingConfiguration()
	{
		std::optional<temporal::EffectiveConfiguration> pending;
		temporal::EffectiveConfiguration current;
		{
			std::scoped_lock lock(_impl->mutex);
			pending = _impl->topology.BeginPendingTransition();
			current = _impl->topology.Effective();
		}
		if (!pending) {
			return;
		}
		const auto reject = [&](const temporal::ProviderResult& a_result,
								temporal::FailureDomain a_domain, std::string_view a_message) {
			std::string message = a_result.message.empty() ? std::string(a_message) : a_result.message;
			L->warn("Rejected a live configuration: {}", message);
			std::scoped_lock lock(_impl->mutex);
			_impl->topology.RejectPendingTransition(pending->revision,
				{ .domain = a_result.failureDomain == temporal::FailureDomain::kNone ?
			                    a_domain :
			                    a_result.failureDomain,
					.message = std::move(message) });
		};

		// Frame generation is fixed at startup; only its configuration moves live.
		auto* presentation = _impl->activePresentation;
		const bool frameGenerationConfigurationChange =
			pending->frameGenerationConfiguration !=
			current.frameGenerationConfiguration;
		if (presentation && pending->frameGenerationEnabled &&
			frameGenerationConfigurationChange) {
			const auto validation =
				presentation->ValidateConfiguration(
					pending->frameGenerationConfiguration);
			if (validation.code ==
				temporal::ProviderResultCode::kSkipped) {
				std::scoped_lock lock(_impl->mutex);
				_impl->topology.DeferTransition(
					pending->revision);
				return;
			}
			if (!validation.Succeeded()) {
				reject(validation, temporal::FailureDomain::kFrameGeneration,
					"The requested frame-generation options are unavailable.");
				return;
			}
		}

		const bool srChange =
			pending->superResolution != current.superResolution ||
			pending->qualityMode != current.qualityMode;
		if (srChange &&
			temporal::IsExternalUpscaler(pending->superResolution)) {
			auto* provider =
				_impl->SuperResolutionProvider(pending->superResolution);
			auto validation = temporal::ProviderResult::Ok();
			if (const auto* state = cs::engine::GetGraphicsState(); !state) {
				validation = {
					.code = temporal::ProviderResultCode::kFailure,
					.message =
						"The requested super-resolution configuration has no current output "
						"extent.",
					.failureDomain = temporal::FailureDomain::kEngine
				};
			} else {
				const auto size = provider->QueryRenderSize(
					{ .outputWidth = state->screenWidth,
						.outputHeight = state->screenHeight,
						.qualityMode = pending->qualityMode });
				if (!size.Succeeded()) {
					validation = size.result;
				}
			}
			if (!validation.Succeeded()) {
				reject(validation, temporal::FailureDomain::kSuperResolution,
					"The requested super-resolution configuration was rejected.");
				return;
			}
		}

		bool committed = false;
		{
			std::scoped_lock lock(_impl->mutex);
			committed =
				_impl->topology.CommitPendingTransition(pending->revision);
			if (committed) {
				const auto& effective = _impl->topology.Effective();
				_impl->effectiveRenderSettings =
					_impl->requestedRenderSettings;
				_impl->effectiveRenderSettings.upscaleMethod =
					static_cast<std::uint32_t>(
						effective.superResolution);
				_impl->effectiveRenderSettings.qualityMode =
					effective.qualityMode;
				_impl->effectiveRenderSettings.enabled =
					effective.superResolutionEnabled;
				_impl->frameGenerationEnabled.store(
					effective.frameGenerationEnabled &&
						!_impl->frameGenerationQuarantined,
					std::memory_order_release);
				if (srChange) {
					_impl->resetEpochs.RequestSuperResolution();
					_impl->resetEpochs.RequestFrameGeneration();
				} else if (frameGenerationConfigurationChange) {
					_impl->resetEpochs.RequestFrameGeneration();
				}
			}
		}
		if (committed) {
			_impl->renderer.ApplyConfiguration(
				_impl->effectiveRenderSettings, _impl->rendererEligible);
		}
	}

	bool TemporalPipeline::OnMainLoopThread() const noexcept
	{
		const auto thread = _impl->mainLoopThread.load(std::memory_order_acquire);
		return thread == 0 || thread == ::GetCurrentThreadId();
	}

	bool TemporalPipeline::LatencyActive() const noexcept
	{
		return _impl->latencyHooksInstalled.load(std::memory_order_acquire) &&
		       _impl->latencyRouter.IsAvailable();
	}

	void TemporalPipeline::ReportLatencyResult(
		const temporal::ProviderResult& a_result) noexcept
	{
		if (a_result.code != temporal::ProviderResultCode::kFailure) {
			return;
		}
		// DLSS-G cannot run without Reflex; elsewhere latency is best effort.
		const bool dlssgDependsOnLatency =
			_impl->activePresentation &&
			_impl->frameGenerationEnabled.load(std::memory_order_acquire) &&
			_impl->activePresentation->IsReady() &&
			[&] {
				std::scoped_lock lock(_impl->mutex);
				return _impl->topology.Effective().frameGeneration == temporal::FrameGenerationMethod::kDLSSG;
			}();
		if (dlssgDependsOnLatency &&
			!_impl->latencyFailureReported.exchange(
				true, std::memory_order_acq_rel)) {
			PostFailure(temporal::FailureDomain::kFrameGeneration,
				a_result.message.empty() ? "The latency provider rejected a call." : a_result.message);
		}
	}

	void TemporalPipeline::EmitLatencyMarkers(
		std::initializer_list<temporal::LatencyMarker> a_markers,
		std::uint64_t a_frame) noexcept
	{
		if (!LatencyActive()) {
			return;
		}
		for (const auto marker : a_markers) {
			ReportLatencyResult(_impl->latencyRouter.SetLatencyMarker(
				marker, static_cast<std::uint32_t>(a_frame)));
		}
	}

	void TemporalPipeline::BeginMainLoopFrame() noexcept
	{
		try {
			ApplyPendingConfiguration();
		} catch (const std::exception& e) {
			PostFailure(temporal::FailureDomain::kEngine,
				std::format(
					"Live temporal configuration failed: {}", e.what()));
		} catch (...) {
			PostFailure(temporal::FailureDomain::kEngine,
				"Live temporal configuration failed.");
		}
		_impl->mainLoopThread.store(::GetCurrentThreadId(), std::memory_order_release);
		std::uint64_t frame = 0;
		temporal::UpscalingSettings renderSettings;
		bool eligible = false;
		double automaticFps = 0.0;
		{
			std::scoped_lock lock(_impl->mutex);
			frame = _impl->latency.BeginFrame();
			renderSettings = _impl->requestedRenderSettings;
			const auto& effective = _impl->topology.Effective();
			renderSettings.upscaleMethod =
				static_cast<std::uint32_t>(
					effective.superResolution);
			renderSettings.qualityMode = effective.qualityMode;
			renderSettings.enabled = effective.superResolutionEnabled;
			_impl->effectiveRenderSettings = renderSettings;
			eligible = _impl->rendererEligible;
			if (_impl->automaticFrameLimit.load(std::memory_order_acquire) &&
				!_impl->vsync.load(std::memory_order_acquire) && _impl->FrameGenerationRunning()) {
				automaticFps = AutomaticFrameLimit(effective, _impl->refreshRate.load(std::memory_order_acquire));
			}
		}
		_impl->renderer.ApplyConfiguration(renderSettings, eligible);
		const auto frameLimitUs = FrameLimitUs(renderSettings, automaticFps);
		bool backendLimits = false;
		if (_impl->latencyHooksInstalled.load(std::memory_order_acquire)) {
			// Configure also lets a backend initialize before it can report availability.
			ReportLatencyResult(_impl->latencyRouter.Configure(ToLatencyOptions(renderSettings, frameLimitUs)));
			if (_impl->latencyRouter.IsAvailable()) {
				const auto result = [&] {
					auto timing = MeasureFrameGenerationCpuPhase(
						FrameGenerationCpuPhase::kLatencySleep);
					return _impl->latencyRouter.Sleep(
						static_cast<std::uint32_t>(frame));
				}();
				ReportLatencyResult(result);
				// FSR frame generation forces Reflex off, and its limit with it.
				backendLimits = result.Succeeded() && _impl->latencyRouter.GetLatencyDiagnostics().effective.frameLimitUs != 0;
			}
		}
		_impl->frameLimitUs.store(frameLimitUs, std::memory_order_relaxed);
		_impl->frameLimitedByTimer.store(frameLimitUs && !backendLimits, std::memory_order_relaxed);
		_impl->frameLimiter.Wait(backendLimits ? 0 : frameLimitUs);
		cs::render::annotation::SetMarker("Temporal/Latency/Sleep");
	}

	void TemporalPipeline::BeginSimulation() noexcept
	{
		std::uint64_t frame = 0;
		{
			std::scoped_lock lock(_impl->mutex);
			if (!_impl->latency.BeginSimulation()) {
				return;
			}
			frame = _impl->latency.Frame();
		}
		EmitLatencyMarkers(
			{ temporal::LatencyMarker::kSimulationStart,
				temporal::LatencyMarker::kInputSample },
			frame);
		cs::render::annotation::SetMarker("Temporal/Latency/SimulationStart");
		cs::render::annotation::SetMarker("Temporal/Latency/InputSample");
	}

	void TemporalPipeline::EndSimulationAndBeginRenderSubmit() noexcept
	{
		std::uint64_t frame = 0;
		{
			std::scoped_lock lock(_impl->mutex);
			if (!_impl->latency.EndSimulationAndBeginRenderSubmit()) {
				return;
			}
			frame = _impl->latency.Frame();
		}
		EmitLatencyMarkers(
			{ temporal::LatencyMarker::kSimulationEnd,
				temporal::LatencyMarker::kRenderSubmitStart },
			frame);
		cs::render::annotation::SetMarker("Temporal/Latency/SimulationEnd");
		cs::render::annotation::SetMarker("Temporal/Latency/RenderSubmitStart");
	}

	void TemporalPipeline::RecordSyncInterval(UINT a_syncInterval) noexcept
	{
		_impl->vsync.store(a_syncInterval != 0, std::memory_order_release);
	}

	void TemporalPipeline::BeginPresentAttempt(UINT a_flags) noexcept
	{
		if (!OnMainLoopThread()) {
			// Loading screens present from the ServingThread, outside any paced frame.
			if (LatencyActive()) {
				_impl->latencyRouter.Pause();
			}
			return;
		}
		const bool testOnly = (a_flags & DXGI_PRESENT_TEST) != 0;
		bool renderSubmitEnd = false;
		std::uint64_t frame = 0;
		{
			std::scoped_lock lock(_impl->mutex);
			renderSubmitEnd =
				_impl->latency.Phase() == temporal::LatencyPhase::kRenderSubmit;
			if (!_impl->latency.BeginPresent(testOnly) || testOnly) {
				return;
			}
			frame = _impl->latency.Frame();
		}
		if (renderSubmitEnd) {
			EmitLatencyMarkers({ temporal::LatencyMarker::kRenderSubmitEnd }, frame);
			cs::render::annotation::SetMarker("Temporal/Latency/RenderSubmitEnd");
		}
		EmitLatencyMarkers({ temporal::LatencyMarker::kPresentStart }, frame);
		cs::render::annotation::SetMarker("Temporal/Latency/PresentStart");
	}

	void TemporalPipeline::EndPresentAttempt(UINT a_flags,
		HRESULT a_result) noexcept
	{
		if (!OnMainLoopThread()) {
			return;
		}
		const bool testOnly = (a_flags & DXGI_PRESENT_TEST) != 0;
		const bool retryable = a_result == DXGI_ERROR_WAS_STILL_DRAWING;
		std::uint64_t frame = 0;
		{
			std::scoped_lock lock(_impl->mutex);
			if (!_impl->latency.EndPresent(testOnly, retryable) || testOnly) {
				return;
			}
			frame = _impl->latency.Frame();
		}
		EmitLatencyMarkers({ temporal::LatencyMarker::kPresentEnd }, frame);
		cs::render::annotation::SetMarker("Temporal/Latency/PresentEnd");
	}

	std::uint64_t TemporalPipeline::CurrentRealFrame() const noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		return _impl->RealFrame();
	}

	void TemporalPipeline::OnDataLoaded()
	{
		_impl->renderer.DisableEngineTAA();
	}

	void TemporalPipeline::OnPreCreateDeviceAndSwapChain(DXGI_SWAP_CHAIN_DESC* a_desc)
	{
		if (a_desc) {
			_impl->refreshRate.store(GetRefreshRate(a_desc->OutputWindow), std::memory_order_release);
		}
		if (!_impl->requestFrozen.load(std::memory_order_acquire)) {
			_impl->creationState.store(TemporalCreationState::kNative,
				std::memory_order_release);
			PostFailure(temporal::FailureDomain::kConfiguration,
				"Graphics creation arrived before the post-preset temporal "
				"request freeze.");
			return;
		}

		temporal::RequestedTopology request;
		{
			std::scoped_lock lock(_impl->mutex);
			request = *_impl->topology.StartupRequest();
		}
		if (request.NeedsBridge()) {
			// Only the session's FG method loads its plugin; the others report unknown.
			const bool frameGeneration = request.StartsFrameGeneration();
			// sl.reflex is the only Reflex path on the D3D12 FG device.
			_impl->streamline.LoadInterposer(
				request.streamlineLogLevel, request.upscalingEligible, request.upscalingEligible,
				frameGeneration && request.frameGeneration == temporal::FrameGenerationMethod::kDLSSG,
				frameGeneration && temporal::IsFsrFamily(request.frameGeneration),
				frameGeneration);
		}
	}

	std::optional<HRESULT> TemporalPipeline::OnReplacementCreateDeviceAndSwapChain(
		CreateDeviceAndSwapChainContext& a_context)
	{
		if (!_impl->requestFrozen.load(std::memory_order_acquire)) {
			return std::nullopt;
		}

		temporal::RequestedTopology request;
		{
			std::scoped_lock lock(_impl->mutex);
			request = *_impl->topology.StartupRequest();
		}
		if (!request.upscalingEligible && !request.frameGenerationEligible &&
			!request.hdrDisplay) {
			return std::nullopt;
		}
		if (!a_context.createDevice || !a_context.swapChainDesc ||
			!a_context.swapChain || !a_context.device ||
			!a_context.immediateContext) {
			PostFailure(temporal::FailureDomain::kTransport,
				"The swap-chain replacement callback received an incomplete "
				"creation request.");
			return std::nullopt;
		}
		// The HDR container needs Windows HDR on at launch.
		bool hdrOutput = false;
		if (request.hdrDisplay) {
			auto* hdrDisplay = features::HDRDisplay::GetSingleton();
			hdrDisplay->SeedFromDisplay(a_context.swapChainDesc->OutputWindow);
			hdrOutput = hdrDisplay->IsWindowsHdrOn();
		}
		if (!request.upscalingEligible && !request.frameGenerationEligible && !hdrOutput) {
			return std::nullopt;
		}
		// The engine creates its chain windowed and enters exclusive fullscreen later.
		const auto* rendererData = RE::BSGraphics::GetRendererData();
		const bool appFullScreen = rendererData && rendererData->appFullScreen;
		L->info("Swap-chain creation: bFull Screen {}, windowed desc {}", appFullScreen, a_context.swapChainDesc->Windowed != FALSE);
		if (appFullScreen || !a_context.swapChainDesc->Windowed) {
			_impl->creationState.store(TemporalCreationState::kNative,
				std::memory_order_release);
			PostFailure(temporal::FailureDomain::kTransport,
				"Upscaling, frame generation and HDR output require windowed or "
				"borderless presentation; exclusive fullscreen keeps native "
				"presentation.");
			return std::nullopt;
		}
		_impl->creationState.store(TemporalCreationState::kCreating,
			std::memory_order_release);
		ID3D11Device* device = nullptr;
		ID3D11DeviceContext* immediateContext = nullptr;
		D3D_FEATURE_LEVEL featureLevel{};
		const HRESULT deviceResult = a_context.createDevice(
			a_context.adapter, a_context.driverType, a_context.software,
			a_context.flags, a_context.featureLevels, a_context.featureLevelCount,
			a_context.sdkVersion, &device, &featureLevel, &immediateContext);
		if (FAILED(deviceResult) || !device || !immediateContext) {
			if (immediateContext) {
				immediateContext->Release();
			}
			if (device) {
				device->Release();
			}
			_impl->creationState.store(TemporalCreationState::kNative,
				std::memory_order_release);
			PostFailure(temporal::FailureDomain::kTransport,
				std::format("Presentation device creation failed "
							"({:#010x}); native creation remains safe.",
					static_cast<std::uint32_t>(deviceResult)));
			return std::nullopt;
		}

		temporal::ProviderResult hostResult;
		try {
			// A failed bridge leaves D3D11 presentation intact.
			const HRESULT bridgeResult = !request.NeedsBridge() ? S_OK : _impl->bridge.Initialize(a_context.adapter, device, immediateContext, _impl->interop, [this] {
				if (_impl->host.GetPresentationProvider()) {
					_impl->latencyRouter.QuarantinePresentation();
				}
			});
			if (FAILED(bridgeResult)) {
				PostFailure(temporal::FailureDomain::kTransport,
					std::format("The interop bridge could not be created ({:#010x}); "
								"super resolution is unavailable.",
						static_cast<std::uint32_t>(bridgeResult)));
			}
			std::string refusal;
			auto* presentation = _impl->StartupFrameGeneration(request, refusal);
			_impl->frameGenerationFallback = refusal;
			hostResult = _impl->host.Initialize(
				_impl->bridge, device, immediateContext, *a_context.swapChainDesc,
				presentation,
				TemporalPresentationCallbacks{
					.clearCapture =
						[] {
							TemporalPipeline::Get()
								.Renderer()
								.ClearFrameGenerationCaptureState();
						},
					.recordFailure =
						[](const char* a_reason) {
							auto& pipeline = TemporalPipeline::Get();
							pipeline.RecordFrameGenerationFailure();
							pipeline.PostFrameFailure(
								temporal::FailureDomain::kFrameGeneration, a_reason);
						},
					.queryFrameState =
						[this] {
							const auto* upscaling = &TemporalPipeline::Get().Renderer();
							const auto [width, height] = upscaling->GetRenderSize();
							const auto jitter = upscaling->GetAppliedJitter();
							const auto realFrame = CurrentRealFrame();
							temporal::FrameGenerationRequest result;
							bool frozen = false;
							const auto slot = _impl->host.GetFrameSlot();
							{
								std::scoped_lock lock(_impl->mutex);
								if (slot < _impl->frozenFrameConstants.size() &&
									_impl->frozenFrameConstants[slot] &&
									_impl->frozenFrameConstants[slot]->realFrame == realFrame) {
									result =
										*_impl->frozenFrameConstants[slot];
									frozen = true;
								}
								result.configuration =
									_impl->topology.Effective()
										.frameGenerationConfiguration;
							}
							result.realFrame = realFrame;
							result.renderWidth = width;
							result.renderHeight = height;
							if (!frozen) {
								result.jitterX = jitter.x;
								result.jitterY = jitter.y;
								result.frameTimeMilliseconds =
									RE::BSTimer::GetSingleton() ? RE::BSTimer::GetSingleton()->realTimeDelta *
																	  1000.0f :
																  0.0f;
							}
							result.enabled = frozen && result.camera.valid;
							if (!frozen) {
								result.resetHistory =
									TemporalPipeline::Get()
										.FrameGenerationResetPending();
							}
							if (result.color.resourceFormat ==
								DXGI_FORMAT_UNKNOWN) {
								result.color = temporal::kFo4PostTonemapSdrContract;
							}
							return result;
						},
					.bindD3D12CaptureTarget =
						[](ID3D12Device* a_device, HWND a_window) {
							auto* renderDoc =
								features::RenderDoc::GetSingleton();
							if (renderDoc->IsHealthy()) {
								renderDoc->BindD3D12CaptureTarget(
									a_device,
									a_window);
							}
						},
					.unbindD3D12CaptureTarget =
						[](ID3D12Device* a_device) {
							features::RenderDoc::GetSingleton()
								->UnbindD3D12CaptureTarget(a_device);
						},
					.bindPresentation =
						[this](const temporal::PresentationBinding& a_binding) {
							_impl->latencyRouter.BindPresentation(a_binding);
						},
					.unbindPresentation =
						[this] { _impl->latencyRouter.UnbindPresentation(); },
					.gameFramePresented =
						[] {
							features::RenderDoc::GetSingleton()
								->OnGameFramePresented();
						},
					.queryHdrOutput =
						hdrOutput ?
							std::function<hdr::OutputSettings()>{
								[] {
									auto* hdrDisplay = features::HDRDisplay::GetSingleton();
									hdrDisplay->RefreshDisplay();
									return hdrDisplay->GetOutputSettings();
								} } :
							std::function<hdr::OutputSettings()>{} });
			_impl->activePresentation = _impl->host.GetPresentationProvider();
		} catch (const std::exception& e) {
			if (FAILED(_impl->host.Rollback())) {
				PostFailure(
					temporal::FailureDomain::kTransport,
					"Presentation host rollback failed after initialization error.");
			}
			hostResult = temporal::ProviderResult::Fail(e.what(), temporal::FailureDomain::kTransport);
		} catch (...) {
			if (FAILED(_impl->host.Rollback())) {
				PostFailure(
					temporal::FailureDomain::kTransport,
					"Presentation host rollback failed after initialization error.");
			}
			hostResult = temporal::ProviderResult::Fail(
				"non-standard exception", temporal::FailureDomain::kTransport);
		}
		if (!hostResult.Succeeded()) {
			// Native presentation: no bridge, no external super resolution.
			(void)_impl->bridge.Rollback();
			immediateContext->Release();
			device->Release();
			_impl->creationState.store(TemporalCreationState::kNative,
				std::memory_order_release);
			PostFailure(hostResult.failureDomain,
				temporal::FormatProviderFailure("Start the presentation host", hostResult) +
					"; native presentation remains active.");
			return std::nullopt;
		}

		if (const auto& fallback = _impl->host.GetPresenterFallback()) {
			_impl->frameGenerationFallback = fallback->message.empty() ? "The frame-generation presenter could not be created." : fallback->message;
		}
		if (!_impl->frameGenerationFallback.empty()) {
			_impl->frameGenerationFallback += " Presenting through D3D11 without frame generation.";
			L->warn("{}", _impl->frameGenerationFallback);
			std::scoped_lock lock(_impl->mutex);
			_impl->SetStandingFailure(temporal::FailureDomain::kFrameGeneration,
				_impl->frameGenerationFallback);
		}
		if (_impl->host.IsHdrDegraded()) {
			FeatureManager::Get().ReportDegraded(
				*features::HDRDisplay::GetSingleton(),
				"HDR output shader failed to compile; presenting SDR");
		}
		*a_context.device = device;
		*a_context.immediateContext = immediateContext;
		*a_context.swapChain = _impl->host.AcquireProxy();
		if (a_context.featureLevel) {
			*a_context.featureLevel = featureLevel;
		}
		_impl->creationState.store(TemporalCreationState::kProxy,
			std::memory_order_release);
		L->info("Temporal pipeline published the D3D11-facing facade on the {} presenter at {:.2f} Hz",
			_impl->activePresentation ? "D3D12 frame-generation" : "D3D11 flip",
			_impl->refreshRate.load(std::memory_order_acquire));
		return S_OK;
	}

	void TemporalPipeline::OnPostCreateDeviceAndSwapChain(
		IDXGIAdapter*, ID3D11Device** a_device,
		IDXGISwapChain** a_swapChain)
	{
		temporal::RequestedTopology request;
		{
			std::scoped_lock lock(_impl->mutex);
			if (!_impl->topology.StartupRequest()) {
				return;
			}
			request = *_impl->topology.StartupRequest();
		}
		if (a_swapChain && *a_swapChain) {
			DXGI_SWAP_CHAIN_DESC desc{};
			if (SUCCEEDED((*a_swapChain)->GetDesc(&desc))) {
				std::scoped_lock lock(_impl->mutex);
				// Startup raises no resize event, so seed the output size here.
				_impl->display.output = { desc.BufferDesc.Width, desc.BufferDesc.Height };
			}
		}

		const bool temporalProxyPath =
			a_swapChain && _impl->host.Owns(*a_swapChain);
		if (temporalProxyPath && a_device) {
			_impl->host.SetOutwardD3D11Device(*a_device);
		}
		auto srAdmission = temporal::AdmitSuperResolution(
			request,
			[&](temporal::SuperResolutionMethod a_method) -> temporal::ProviderResult {
				if (!_impl->bridge.IsReady()) {
					return {
						.code = temporal::ProviderResultCode::kUnavailable,
						.message = "Native super resolution has no usable D3D12 transport after presentation initialization."
					};
				}
				return _impl->SuperResolutionProvider(a_method)->Initialize({ .device = _impl->bridge.GetD3D12Device() });
			});
		if (!srAdmission.detail.empty())
			L->warn("{}", srAdmission.detail);

		temporal::SessionTopology session;
		session.valid = true;
		session.proxyInstalled = temporalProxyPath;
		session.latencyHooksInstalled =
			_impl->latencyHooksInstalled.load(std::memory_order_acquire);
		session.admittedSr = srAdmission.methods;
		session.rejectionReason = srAdmission.detail;
		session.admittedFg[static_cast<std::size_t>(
			temporal::FrameGenerationMethod::kOff)] = temporalProxyPath;
		session.hdrDisplay = request.hdrDisplay;
		// The presenter was chosen at creation; only its method is admitted.
		if (temporalProxyPath && _impl->activePresentation) {
			session.admittedFg[static_cast<std::size_t>(request.frameGeneration)] = true;
			session.activeFg = request.frameGeneration;
		}
		session.frameGenerationFallback = _impl->frameGenerationFallback;

		bool admitted = false;
		temporal::UpscalingSettings admittedSettings;
		{
			std::scoped_lock lock(_impl->mutex);
			admitted = _impl->topology.Admit(std::move(session));
			if (admitted) {
				const auto& effective = _impl->topology.Effective();
				_impl->effectiveRenderSettings.upscaleMethod =
					static_cast<std::uint32_t>(
						effective.superResolution);
				_impl->effectiveRenderSettings.qualityMode =
					effective.qualityMode;
				_impl->effectiveRenderSettings.enabled =
					effective.superResolutionEnabled;
				_impl->frameGenerationEnabled.store(
					effective.frameGenerationEnabled &&
						effective.frameGeneration !=
							temporal::FrameGenerationMethod::kOff &&
						!_impl->frameGenerationQuarantined,
					std::memory_order_release);
				admittedSettings = _impl->effectiveRenderSettings;
			}
		}
		// A wrapping plugin retried creation; the first device keeps the session.
		if (!admitted && (request.upscalingEligible || request.frameGenerationEligible || request.hdrDisplay)) {
			PostFailure(temporal::FailureDomain::kConfiguration,
				"The D3D11 device was created again; Upscaling, Frame Generation and HDR Display stay bound to "
				"the first device. Disable them while another plugin owns device creation.");
		}
		if (admitted && !temporalProxyPath) {
			_impl->creationState.store(TemporalCreationState::kNative,
				std::memory_order_release);
		}
		if (admitted) {
			_impl->renderer.ApplyConfiguration(
				admittedSettings, _impl->rendererEligible);
		}
	}

	void TemporalPipeline::OnD3D11Ready(IDXGIAdapter* a_adapter,
		ID3D11Device* a_device)
	{
		_impl->d3d11Ready.store(true, std::memory_order_release);
		bool active = false;
		{
			std::scoped_lock lock(_impl->mutex);
			const auto& request = _impl->topology.Request();
			active = request &&
			         (request->upscalingEligible || request->frameGenerationEligible);
		}
		if (active) {
			_impl->renderer.OnD3D11Ready(a_adapter, a_device);
		}
	}

	TemporalRenderer& TemporalPipeline::Renderer() noexcept
	{
		return _impl->renderer;
	}

	void TemporalPipeline::PostFailure(temporal::FailureDomain a_domain,
		std::string a_message) noexcept
	{
		Report(a_domain, std::move(a_message), false, false);
	}

	void TemporalPipeline::PostFrameFailure(temporal::FailureDomain a_domain,
		std::string a_message) noexcept
	{
		Report(a_domain, std::move(a_message), false, true);
	}

	void TemporalPipeline::Quarantine(temporal::FailureDomain a_domain,
		std::string a_message) noexcept
	{
		Report(a_domain, std::move(a_message), true, false);
	}

	void TemporalPipeline::Report(temporal::FailureDomain a_domain,
		std::string a_message, bool a_quarantine, bool a_perFrame) noexcept
	{
		try {
			std::array<TemporalTraceEntry, Impl::kTraceCapacity> trace;
			std::size_t traceCount = 0;
			std::uint64_t traceSequence = 0;
			{
				std::scoped_lock lock(_impl->mutex);
				// A skipped frame repeats its message every frame.
				auto& stored = a_perFrame ? _impl->frameFailure : _impl->standingFailure;
				if (!a_quarantine && stored.domain == a_domain &&
					stored.message == a_message) {
					return;
				}
				if (a_perFrame) {
					stored = { .domain = a_domain, .message = a_message };
				} else {
					_impl->SetStandingFailure(a_domain, a_message);
				}
				const auto& effective = _impl->topology.Effective();
				auto impact = temporal::ClassifyFailure(
					a_domain, effective.superResolution, effective.frameGeneration);
				const auto& session = _impl->topology.Session();
				const bool runtimeActive = a_quarantine && session && session->valid;
				if (runtimeActive) {
					_impl->topology.Quarantine(impact,
						_impl->configurationRevision.fetch_add(
							1, std::memory_order_acq_rel) +
							1,
						a_message);
				}
				if (runtimeActive && impact.superResolution) {
					_impl->rendererEligible = false;
					_impl->resetEpochs.RequestSuperResolution();
					_impl->resetEpochs.RequestFrameGeneration();
				}
				if (runtimeActive && impact.frameGeneration) {
					_impl->frameGenerationQuarantined = true;
					_impl->frameGenerationEnabled.store(false, std::memory_order_release);
					_impl->resetEpochs.RequestFrameGeneration();
				}
				if (_impl->detailedTracing) {
					trace = _impl->trace;
					traceCount = _impl->traceCount;
					traceSequence = _impl->traceSequence;
				}
			}

			L->error("Temporal pipeline failure [{}]: {}",
				static_cast<unsigned>(a_domain), a_message);
			const auto firstSequence =
				traceSequence >= traceCount ? traceSequence - traceCount + 1 : 1;
			for (auto sequence = firstSequence; sequence <= traceSequence; ++sequence) {
				const auto& entry = trace[(sequence - 1) % trace.size()];
				L->error(
					"Temporal trace seq={} real={} engine={} slot={} event={} "
					"hr={:#010x}",
					entry.sequence, entry.realFrame, entry.engineFrame, entry.slot,
					static_cast<unsigned>(entry.event),
					static_cast<std::uint32_t>(entry.result));
			}
		} catch (...) {
		}
	}

	void TemporalPipeline::FailSuperResolutionToNative(
		std::string a_reason) noexcept
	{
		PostFailure(temporal::FailureDomain::kSuperResolution, a_reason);
		try {
			const auto revision =
				_impl->configurationRevision.fetch_add(1, std::memory_order_acq_rel) +
				1;
			std::scoped_lock lock(_impl->mutex);
			_impl->topology.FailSuperResolutionToNative(revision);
			_impl->effectiveRenderSettings.upscaleMethod =
				static_cast<std::uint32_t>(
					temporal::SuperResolutionMethod::kTAA);
			_impl->effectiveRenderSettings.enabled = true;
			_impl->resetEpochs.RequestSuperResolution();
			_impl->resetEpochs.RequestFrameGeneration();
		} catch (...) {
		}
	}

	void TemporalPipeline::OnDisplayResized(
		std::uint32_t a_width, std::uint32_t a_height) noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		_impl->display.output = { a_width, a_height };
		_impl->resetEpochs.RequestSuperResolution();
		_impl->resetEpochs.RequestFrameGeneration();
		_impl->topology.RetrySuperResolution(
			_impl->configurationRevision.fetch_add(1, std::memory_order_acq_rel) + 1);
		_impl->bridge.SuperResolutionPolicy().Retry();
		_impl->frameFailure = {};
	}

	void TemporalPipeline::RequestSuperResolutionReset() noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		_impl->resetEpochs.RequestSuperResolution();
	}

	temporal::FailurePolicy& TemporalPipeline::SuperResolutionPolicy() noexcept
	{
		return _impl->bridge.SuperResolutionPolicy();
	}

	bool TemporalPipeline::ClaimWorldFrame(std::uint64_t a_engineFrame) noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		return _impl->worldFrameClaim.Claim(_impl->RealFrame(), a_engineFrame);
	}

	void TemporalPipeline::SkipWorldFrame() noexcept
	{
		_impl->renderer.ClearFrameGenerationCaptureState();
		std::scoped_lock lock(_impl->mutex);
		_impl->resetEpochs.RequestSuperResolution();
		_impl->resetEpochs.SetFrameGenerationInterrupted(true);
	}

	void TemporalPipeline::RequestFrameGenerationReset() noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		_impl->resetEpochs.RequestFrameGeneration();
	}

	void TemporalPipeline::SetFrameGenerationInterrupted(
		bool a_interrupted) noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		_impl->resetEpochs.SetFrameGenerationInterrupted(a_interrupted);
	}

	bool TemporalPipeline::SuperResolutionResetPending() const noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		return _impl->resetEpochs.SuperResolutionPending();
	}

	bool TemporalPipeline::ArmFrameGenerationReset() noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		return _impl->resetEpochs.ArmFrameGeneration();
	}

	bool TemporalPipeline::FrameGenerationResetPending() const noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		const auto& effective = _impl->topology.Effective();
		return _impl->resetEpochs.FrameGenerationPending() ||
		       (UsesSharedStreamlineConstants(effective) &&
				   _impl->resetEpochs.SuperResolutionPending());
	}

	void TemporalPipeline::ConsumeSuperResolutionReset(bool a_completed) noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		_impl->resetEpochs.ConsumeSuperResolution(a_completed);
	}

	void TemporalPipeline::FreezeFrameConstants(
		std::uint32_t a_slot,
		const temporal::FrameGenerationRequest& a_request) noexcept
	{
		if (a_slot >= _impl->frozenFrameConstants.size()) {
			return;
		}
		std::scoped_lock lock(_impl->mutex);
		auto& frozen = _impl->frozenFrameConstants[a_slot];
		if (frozen && frozen->realFrame == a_request.realFrame &&
			frozen->camera.engineFrame == a_request.camera.engineFrame) {
			return;
		}
		frozen = a_request;
	}

	bool TemporalPipeline::ApplyFrozenFrameConstants(
		temporal::SuperResolutionRequest& a_request) const noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		for (const auto& frozen : _impl->frozenFrameConstants) {
			if (!frozen || frozen->realFrame != a_request.realFrame ||
				frozen->camera.engineFrame != a_request.engineFrame) {
				continue;
			}
			a_request.jitterX = frozen->jitterX;
			a_request.jitterY = frozen->jitterY;
			a_request.frameTimeMilliseconds =
				frozen->frameTimeMilliseconds;
			a_request.camera = frozen->camera;
			// One sl::Constants reset serves both consumers of this frame.
			a_request.resetHistory = a_request.resetHistory || frozen->resetHistory;
			return true;
		}
		return false;
	}

	bool TemporalPipeline::RecordInputPacket(std::uint64_t a_engineFrame,
		Extent a_renderExtent,
		Extent a_outputExtent,
		std::uint32_t a_slot) noexcept
	{
		if (a_slot >= _impl->frames.size()) {
			PostFailure(temporal::FailureDomain::kEngine,
				"Frame slot index is out of range.");
			return false;
		}
		std::string failure;
		bool valid = false;
		{
			std::scoped_lock lock(_impl->mutex);
			auto& frame = _impl->frames[a_slot];
			valid = frame.Capture({ .realFrame = _impl->RealFrame(),
									  .engineFrame = a_engineFrame,
									  .slot = a_slot },
				a_renderExtent, a_outputExtent);
			if (valid) {
				_impl->currentFrameSlot = a_slot;
				_impl->Trace(TemporalTraceEvent::kInputPacket, frame);
			} else {
				failure = frame.Failure();
			}
		}
		if (!valid) {
			PostFrameFailure(temporal::FailureDomain::kPresentation,
				failure.empty() ? "Frame-generation input packet was rejected" : failure);
		}
		return valid;
	}

	bool TemporalPipeline::PreparePresent(std::uint32_t a_slot) noexcept
	{
		if (a_slot >= _impl->frames.size()) {
			return false;
		}
		std::string failure;
		bool prepared = false;
		{
			std::scoped_lock lock(_impl->mutex);
			auto& frame = _impl->frames[a_slot];
			if (frame.Phase() == temporal::FramePhase::kPresentPrepared) {
				return true;
			}
			prepared = frame.PreparePresent();
			if (prepared) {
				_impl->Trace(TemporalTraceEvent::kPresentPrepared, frame);
			} else {
				failure = frame.Failure();
			}
		}
		if (!prepared) {
			PostFrameFailure(temporal::FailureDomain::kPresentation,
				failure.empty() ? "Frame-generation presentation packet was rejected" : failure);
		}
		return prepared;
	}

	void TemporalPipeline::SetFrameGenerationPrepared(std::uint32_t a_slot,
		bool a_prepared) noexcept
	{
		if (a_slot >= _impl->frames.size()) {
			return;
		}
		std::scoped_lock lock(_impl->mutex);
		_impl->frames[a_slot].SetFrameGenerationPrepared(a_prepared);
	}

	void TemporalPipeline::RecordPresentAttempt(std::uint32_t a_slot, UINT a_flags,
		HRESULT a_result) noexcept
	{
		if (a_slot >= _impl->frames.size()) {
			return;
		}
		std::string failure;
		{
			std::scoped_lock lock(_impl->mutex);
			auto& frame = _impl->frames[a_slot];
			const bool testOnly = (a_flags & DXGI_PRESENT_TEST) != 0;
			const bool retryable = a_result == DXGI_ERROR_WAS_STILL_DRAWING;
			const bool accepted = SUCCEEDED(a_result);
			const bool occluded = a_result == DXGI_STATUS_OCCLUDED;
			const bool consumedFrameGenerationReset =
				frame.FrameGenerationPrepared() && !testOnly && a_result == S_OK;
			_impl->Trace(testOnly ? TemporalTraceEvent::kPresentTest : retryable ? TemporalTraceEvent::kPresentRetry :
																   occluded      ? TemporalTraceEvent::kPresentOccluded :
																   accepted      ? TemporalTraceEvent::kPresentAccepted :
																				   TemporalTraceEvent::kPresentFailed,
				frame, a_result);
			if (!frame.PresentAttempt(testOnly, accepted, retryable) ||
				(!testOnly && accepted && !retryable && !frame.Retire())) {
				failure = frame.Failure();
			} else if (consumedFrameGenerationReset) {
				_impl->resetEpochs.ConsumeFrameGeneration(true);
				_impl->frameFailure = {};
			}
			if (!testOnly && !retryable) {
				_impl->frozenFrameConstants[a_slot].reset();
			}
		}
		if (!failure.empty()) {
			PostFrameFailure(temporal::FailureDomain::kPresentation, failure);
		}
	}

	void TemporalPipeline::RecordGeneratedFrames(
		std::optional<std::uint32_t> a_count) noexcept
	{
		if (a_count) {
			_impl->generatedFrames.fetch_add(*a_count, std::memory_order_relaxed);
		}
		_impl->generatedFrameCountAvailable.store(a_count.has_value(),
			std::memory_order_relaxed);
	}

	void TemporalPipeline::RecordPresentedFrames(
		std::optional<std::uint32_t> a_count) noexcept
	{
		if (a_count) {
			_impl->providerPresentedFrames.fetch_add(*a_count,
				std::memory_order_relaxed);
		}
		_impl->providerPresentedFrameCountAvailable.store(a_count.has_value(),
			std::memory_order_relaxed);
	}

	FrameGenerationCpuTimingCollector<>::Scope
	TemporalPipeline::MeasureFrameGenerationCpuPhase(
		FrameGenerationCpuPhase a_phase) noexcept
	{
		return _impl->frameGenerationCpuTimings.Measure(a_phase);
	}

	void TemporalPipeline::RecordFrameGenerationFrameTimeInput(
		float a_milliseconds) noexcept
	{
		_impl->frameGenerationCpuTimings.RecordFrameTimeInput(
			static_cast<double>(a_milliseconds));
	}

	TemporalPipelineStatus TemporalPipeline::GetStatus() const
	{
		std::scoped_lock lock(_impl->mutex);
		TemporalPipelineStatus status;
		if (_impl->topology.Request()) {
			status.requested = *_impl->topology.Request();
		}
		status.effective = _impl->topology.Effective();
		status.pending = _impl->topology.Pending();
		if (_impl->topology.Session()) {
			status.session = *_impl->topology.Session();
		}
		status.display = _impl->display;
		const temporal::Failure admission{
			.domain = status.session.rejectionReason.empty() ?
			              temporal::FailureDomain::kNone :
			              temporal::FailureDomain::kSuperResolution,
			.message = status.session.rejectionReason
		};
		const temporal::Failure* failure = &admission;
		// A rejected request keeps the old setup running, so live failures win.
		for (const auto* candidate : std::array<const temporal::Failure*, 3>{
				 &_impl->frameFailure, &_impl->standingFailure, &_impl->topology.Rejection() }) {
			if (candidate->domain != temporal::FailureDomain::kNone) {
				failure = candidate;
				break;
			}
		}
		status.failureDomain = failure->domain;
		status.failure = failure->message;
		status.creationState = _impl->creationState.load(std::memory_order_acquire);
		status.requestFrozen = _impl->requestFrozen.load(std::memory_order_acquire);
		status.d3d11Ready = _impl->d3d11Ready.load(std::memory_order_acquire);
		status.latencyHooksInstalled =
			_impl->latencyHooksInstalled.load(std::memory_order_acquire);
		status.latencySdkActive = LatencyActive();
		status.latency = _impl->latencyRouter.GetLatencyDiagnostics();
		status.latencyBackend = _impl->latencyRouter.Selected();
		status.latencyBackends = _impl->latencyRouter.BackendStatus();
		status.latencyPhase = _impl->latency.Phase();
		status.refreshRate = _impl->refreshRate.load(std::memory_order_acquire);
		status.frameLimitUs = _impl->frameLimitUs.load(std::memory_order_relaxed);
		status.frameLimitedByTimer = _impl->frameLimitedByTimer.load(std::memory_order_relaxed);
		const auto& frame = _impl->frames[_impl->currentFrameSlot];
		status.framePhase = frame.Phase();
		status.realFrame = _impl->latency.Frame();
		status.engineFrame = frame.Identity().engineFrame;
		status.frameSlot = frame.Identity().slot;
		status.presentAttempts = frame.PresentAttempts();
		status.superResolutionResetRequested =
			_impl->resetEpochs.SuperResolutionRequested();
		status.superResolutionResetConsumed =
			_impl->resetEpochs.SuperResolutionConsumed();
		status.frameGenerationResetRequested =
			_impl->resetEpochs.FrameGenerationRequested();
		status.frameGenerationResetConsumed =
			_impl->resetEpochs.FrameGenerationConsumed();
		status.traceSequence = _impl->traceSequence;
		status.traceEntryCount = static_cast<std::uint32_t>(_impl->traceCount);
		status.transitionInFlight = _impl->topology.TransitionInFlight();
		return status;
	}

	temporal::EffectiveConfiguration
	TemporalPipeline::GetEffectiveConfiguration() const
	{
		std::scoped_lock lock(_impl->mutex);
		return _impl->topology.Effective();
	}

	ID3D12Device* TemporalPipeline::GetSharedD3D12Device() const noexcept
	{
		const auto& bridge = _impl->bridge;
		return bridge.IsReady() && !bridge.IsQuarantined() ? bridge.NativeDevice() : nullptr;
	}

	bool TemporalPipeline::IsFrameGenerationProxyActive() const noexcept
	{
		return _impl->creationState.load(std::memory_order_acquire) ==
		       TemporalCreationState::kProxy;
	}

	bool TemporalPipeline::IsFrameGenerationPresenterActive() const noexcept
	{
		return IsFrameGenerationProxyActive() && _impl->host.GetPresentationProvider();
	}

	bool TemporalPipeline::IsHdrContainerActive() const noexcept
	{
		return IsFrameGenerationProxyActive() && _impl->host.IsHdrContainer();
	}

	bool TemporalPipeline::ComposeToTarget(ID3D11ShaderResourceView& a_frame, ID3D11UnorderedAccessView& a_output,
		UINT a_width, UINT a_height, const hdr::OutputSettings& a_settings) noexcept
	{
		return IsHdrContainerActive() &&
		       _impl->host.ComposeToTarget(a_frame, a_output, a_width, a_height, a_settings);
	}

	bool TemporalPipeline::EncodeHudless(ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height) noexcept
	{
		const auto* proxy = _impl->host.GetProxyTexture();
		return proxy && proxy->srv11 &&
		       ComposeToTarget(*proxy->srv11, a_output, a_width, a_height,
				   features::HDRDisplay::GetSingleton()->GetOutputSettings());
	}

	bool TemporalPipeline::CanGenerateFrame(const FrameState& a_frame) const noexcept
	{
		const bool excludedMenu = a_frame.paused || a_frame.mainOrLoading;
		return IsFrameGenerationPresenterActive() && _impl->host.IsFrameGenerationReady() &&
		       _impl->frameGenerationEnabled.load(std::memory_order_acquire) &&
		       (!excludedMenu || _impl->allowFrameGenerationInMenus.load(std::memory_order_acquire));
	}

	FrameGenerationDiagnostics
	TemporalPipeline::GetFrameGenerationDiagnostics(
		bool a_includeLiveEngineState) const noexcept
	{
		auto cpuTimings = _impl->frameGenerationCpuTimings.GetSnapshot();
		if (!_impl->detailedTracing.load(std::memory_order_acquire)) {
			cpuTimings = {};
		}
		const auto* state = a_includeLiveEngineState ? cs::engine::GetGraphicsState() : nullptr;
		const auto camera = cs::engine::GetCapturedWorldCameraRecord();
		const float fov = temporal::BuildFrameGenerationCamera(camera,
			state ? state->screenWidth : 0, state ? state->screenHeight : 0)
		                      .verticalFov;
		const std::int64_t frameDelta =
			camera && state ? static_cast<std::int64_t>(state->frameCount) -
								  static_cast<std::int64_t>(camera->frameCount) :
							  0;
		bool ready = false;
		bool active = false;
		{
			std::scoped_lock lock(_impl->mutex);
			ready = _impl->host.IsFrameGenerationReady();
			active = _impl->FrameGenerationRunning();
		}
		return {
			.ready = ready,
			.active = active,
			.inputsCaptured = _impl->inputsCaptured.load(std::memory_order_relaxed),
			.hudlessPending =
				_impl->hudlessCapturePending.load(std::memory_order_relaxed),
			.inputColor = IsHdrContainerActive() ? temporal::ContainerContract(features::HDRDisplay::GetSingleton()->IsHdrActive()) : temporal::kFo4PostTonemapSdrContract,
			.alphaConditioned =
				_impl->alphaConditioned.load(std::memory_order_relaxed),
			.conditionedCaptures =
				_impl->conditionedCaptures.load(std::memory_order_relaxed),
			.rawCaptures = _impl->rawCaptures.load(std::memory_order_relaxed),
			.dispatches =
				_impl->frameGenerationDispatches.load(std::memory_order_relaxed),
			.generatedFrames = _impl->generatedFrames.load(std::memory_order_relaxed),
			.generatedFrameCountAvailable =
				_impl->generatedFrameCountAvailable.load(std::memory_order_relaxed),
			.providerPresentedFrames =
				_impl->providerPresentedFrames.load(std::memory_order_relaxed),
			.providerPresentedFrameCountAvailable =
				_impl->providerPresentedFrameCountAvailable.load(
					std::memory_order_relaxed),
			.capabilities = GetFrameGenerationCapabilities(),
			.failures =
				_impl->frameGenerationFailures.load(std::memory_order_relaxed),
			.cameraValid = camera.has_value() && fov > 0.0f,
			.cameraFrameDelta = frameDelta,
			.cameraFovDegrees =
				static_cast<double>(fov) * 180.0 /
				std::numbers::pi,
			.cpuTiming = cpuTimings
		};
	}

	const temporal::PresentInputRetirementDiagnostics&
	TemporalPipeline::GetInputRetirementDiagnostics() const noexcept
	{
		return _impl->host.GetInputRetirementDiagnostics();
	}

	temporal::FrameGenerationCapabilities
	TemporalPipeline::GetFrameGenerationCapabilities() const noexcept
	{
		auto capabilities = _impl->streamline.GetDLSSGCapabilities();
		capabilities.vsyncEnabled = _impl->vsync.load(std::memory_order_acquire);
		return capabilities;
	}

	TemporalPipeline::FrameGenerationCaptureResources
	TemporalPipeline::GetFrameGenerationCaptureResources() const noexcept
	{
		const auto captureTexture = [](const auto* a_texture) {
			return a_texture ? FrameGenerationCaptureResources::
			                       Texture{ .resource = a_texture->texture11.get(),
									   .srv = a_texture->srv11.get(),
									   .uav = a_texture->uav11.get() } :
			                   FrameGenerationCaptureResources::Texture{};
		};
		return { .ready = _impl->host.IsFrameGenerationReady(),
			.motion = captureTexture(_impl->host.GetMotionTexture()),
			.depth = captureTexture(_impl->host.GetDepthTexture()),
			.hudlessColor = captureTexture(_impl->host.GetHudlessTexture()),
			.hdrContainer = _impl->host.IsHdrContainer(),
			.interpolateUi = _impl->interpolateFrameGenerationUi.load(std::memory_order_acquire),
			.width = _impl->host.GetWidth(),
			.height = _impl->host.GetHeight(),
			.frameSlot = _impl->host.GetFrameSlot() };
	}

	bool TemporalPipeline::AcquireFrameGenerationInputWrite() noexcept
	{
		return _impl->host.AcquireFrameGenerationInputWrite();
	}

	bool TemporalPipeline::ReShadeEffectsEnabled() noexcept
	{
		return _impl->host.ReShadeEffectsEnabled();
	}

	void TemporalPipeline::RenderReShadeEffects(ID3D11DeviceContext& a_context,
		ID3D11Resource& a_color, ID3D11ShaderResourceView* a_depth) noexcept
	{
		// At this seam the scene's white is paper white; SDR is not scRGB.
		const auto* hdrDisplay = features::HDRDisplay::GetSingleton();
		_impl->host.RenderReShadeEffects(a_context, a_color, a_depth,
			hdrDisplay->IsHdrActive() ? hdrDisplay->GetOutputSettings().paperWhite : 0.0f);
	}

	void TemporalPipeline::AbandonFrameGenerationFrames() noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		for (auto& frame : _impl->frames) {
			frame.Abandon();
		}
		for (auto& frozen : _impl->frozenFrameConstants) {
			frozen.reset();
		}
	}

	void TemporalPipeline::FailFrameGenerationFrame(const char* a_reason) noexcept
	{
		_impl->host.FailFrame(a_reason);
	}

	void TemporalPipeline::ResetFrameGenerationCaptureDiagnostics() noexcept
	{
		_impl->inputsCaptured.store(false, std::memory_order_relaxed);
		_impl->hudlessCapturePending.store(false, std::memory_order_relaxed);
		_impl->alphaConditioned.store(false, std::memory_order_relaxed);
	}

	void TemporalPipeline::RecordFrameGenerationCapture(
		bool a_alphaConditioned) noexcept
	{
		_impl->inputsCaptured.store(true, std::memory_order_relaxed);
		_impl->hudlessCapturePending.store(true, std::memory_order_relaxed);
		_impl->alphaConditioned.store(a_alphaConditioned, std::memory_order_relaxed);
		if (a_alphaConditioned) {
			_impl->conditionedCaptures.fetch_add(1, std::memory_order_relaxed);
		} else {
			_impl->rawCaptures.fetch_add(1, std::memory_order_relaxed);
		}
	}

	void TemporalPipeline::SetHudlessCapturePending(bool a_pending) noexcept
	{
		_impl->hudlessCapturePending.store(a_pending, std::memory_order_relaxed);
	}

	void TemporalPipeline::RecordFrameGenerationDispatch() noexcept
	{
		_impl->frameGenerationDispatches.fetch_add(1, std::memory_order_relaxed);
	}

	void TemporalPipeline::RecordFrameGenerationFailure() noexcept
	{
		_impl->frameGenerationFailures.fetch_add(1, std::memory_order_relaxed);
	}

	temporal::ProviderResult TemporalPipeline::EvaluateSuperResolution(
		temporal::SuperResolutionMethod a_method,
		const temporal::SuperResolutionRequest& a_request)
	{
		auto* provider = _impl->SuperResolutionProvider(a_method);
		if (!provider) {
			return { .code = temporal::ProviderResultCode::kUnavailable,
				.message = "No external super-resolution provider is active." };
		}
		if (provider->NeedsRetirement(a_request)) {
			const auto release = DestroySuperResolutionResources(a_method);
			if (!release.Succeeded())
				return release;
		}
		return _impl->bridge.EvaluateD3D12SuperResolution(
			*provider, a_request);
	}

	bool TemporalPipeline::WaitForSuperResolutionOutput(
		std::uint64_t a_fence) noexcept
	{
		if (FAILED(_impl->bridge.D3D11WaitsForQueue(a_fence))) {
			_impl->bridge.Quarantine(
				"The D3D11 context could not wait on the super-resolution output.");
			return false;
		}
		return true;
	}

	temporal::SuperResolutionSizeResult
	TemporalPipeline::QuerySuperResolutionRenderSize(
		temporal::SuperResolutionMethod a_method,
		const temporal::SuperResolutionSizeRequest& a_request)
	{
		if (!IsSuperResolutionAdmitted(a_method)) {
			return {
				.result = {
					.code = temporal::ProviderResultCode::kUnavailable,
					.message =
						"The selected super-resolution provider was not admitted." }
			};
		}

		if (auto* provider = _impl->SuperResolutionProvider(a_method)) {
			return provider->QueryRenderSize(a_request);
		} else {
			return { .result = { .code = temporal::ProviderResultCode::kUnavailable,
						 .message =
							 "No external super-resolution provider is active." } };
		}
	}

	bool TemporalPipeline::IsSuperResolutionAdmitted(
		temporal::SuperResolutionMethod a_method) const noexcept
	{
		std::scoped_lock lock(_impl->mutex);
		return _impl->topology.IsAdmitted(a_method);
	}

	std::unique_ptr<cs::buffer::Texture2D>
	TemporalPipeline::CreateSuperResolutionTexture(
		const D3D11_TEXTURE2D_DESC& a_desc,
		std::string_view a_name)
	{
		if (_impl->bridge.IsReady()) {
			return _impl->bridge.CreateSharedTexture(a_desc, a_name);
		}
		return std::make_unique<cs::buffer::Texture2D>(a_desc);
	}

	temporal::ProviderResult TemporalPipeline::DestroySuperResolutionResources(
		temporal::SuperResolutionMethod a_method) noexcept
	{
		if (auto* provider = _impl->SuperResolutionProvider(a_method)) {
			const HRESULT drainResult = _impl->bridge.Drain();
			if (FAILED(drainResult)) {
				return {
					.code = temporal::ProviderResultCode::kFailure,
					.hresult = drainResult,
					.message =
						"The D3D12 queue did not drain before super-resolution "
						"resource destruction.",
					.failureDomain = temporal::FailureDomain::kTransport
				};
			}
			return provider->DestroyAfterDrain();
		}
		return { .code = temporal::ProviderResultCode::kSuccess };
	}

	temporal::FidelityFXCapabilities
	TemporalPipeline::GetFidelityFXCapabilities() const noexcept
	{
		return _impl->streamline.GetFidelityFXCapabilities();
	}

	FrameGenerationDebugTexture TemporalPipeline::GetFrameGenerationDebugTexture(
		FrameGenerationDebugResource a_resource) const noexcept
	{
		const SharedD3D11D3D12Texture* resource = nullptr;
		switch (a_resource) {
		case FrameGenerationDebugResource::kHudless:
			resource = _impl->host.GetHudlessTexture();
			break;
		case FrameGenerationDebugResource::kFinal:
			resource = _impl->host.GetProxyTexture();
			break;
		case FrameGenerationDebugResource::kDepth:
			resource = _impl->host.GetDepthTexture();
			break;
		case FrameGenerationDebugResource::kMotion:
			resource = _impl->host.GetMotionTexture();
			break;
		case FrameGenerationDebugResource::kOff:
			break;
		}
		return resource && resource->srv11 ? FrameGenerationDebugTexture{ .srv = resource->srv11.get(),
			.width = _impl->host.GetWidth(),
			.height =
				_impl->host.GetHeight() } :
		                                     FrameGenerationDebugTexture{};
	}

}  // namespace cs::render
