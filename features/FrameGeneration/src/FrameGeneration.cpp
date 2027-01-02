#include "FrameGeneration.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/TemporalPipeline.h"
#include "Render/TemporalPresentation.h"
#include "Render/TemporalRenderer.h"
#include "Telemetry/Telemetry.h"
#include "Upscaling.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.framegeneration");

		const char* AvailabilityName(
			render::temporal::CapabilityAvailability a_availability) noexcept
		{
			switch (a_availability) {
			case render::temporal::CapabilityAvailability::kUnsupported:
				return "unsupported";
			case render::temporal::CapabilityAvailability::kSupported:
				return "supported";
			case render::temporal::CapabilityAvailability::kUnknown:
				break;
			}
			return "unknown";
		}

		std::string_view TransferName(render::temporal::TransferFunction a_transfer) noexcept
		{
			return a_transfer == render::temporal::TransferFunction::kPQ ? "pq" : "gamma_2_2";
		}

		std::string_view MethodName(std::uint32_t a_method) noexcept
		{
			return render::temporal::presentation::Name(
				static_cast<FrameGeneration::Method>(a_method));
		}

		struct RetirementCounterField
		{
			std::string_view name;
			std::atomic_uint64_t render::temporal::PresentInputRetirementDiagnostics::* value;
		};

		constexpr std::array kRetirementCounterFields{
			RetirementCounterField{
				"input_retirement_acquisitions",
				&render::temporal::PresentInputRetirementDiagnostics::acquisitions },
			RetirementCounterField{
				"input_retirement_immediate_acquisitions",
				&render::temporal::PresentInputRetirementDiagnostics::
					immediateAcquisitions },
			RetirementCounterField{
				"input_retirement_gpu_waits",
				&render::temporal::PresentInputRetirementDiagnostics::gpuWaits },
			RetirementCounterField{
				"input_retirement_global_drain_attempts",
				&render::temporal::PresentInputRetirementDiagnostics::
					globalDrainAttempts },
			RetirementCounterField{
				"input_retirement_global_drain_failures",
				&render::temporal::PresentInputRetirementDiagnostics::
					globalDrainFailures },
			RetirementCounterField{
				"input_retirement_wait_failures",
				&render::temporal::PresentInputRetirementDiagnostics::waitFailures },
			RetirementCounterField{
				"input_retirement_signals",
				&render::temporal::PresentInputRetirementDiagnostics::signals },
			RetirementCounterField{
				"input_retirement_signal_failures",
				&render::temporal::PresentInputRetirementDiagnostics::signalFailures },
			RetirementCounterField{
				"input_retirement_violations",
				&render::temporal::PresentInputRetirementDiagnostics::violations },
			RetirementCounterField{
				"input_retirement_resize_global_drains",
				&render::temporal::PresentInputRetirementDiagnostics::resizeDrains },
			RetirementCounterField{
				"input_retirement_teardown_global_drains",
				&render::temporal::PresentInputRetirementDiagnostics::teardownDrains },
			RetirementCounterField{
				"input_retirement_last_real_frame",
				&render::temporal::PresentInputRetirementDiagnostics::lastRealFrame },
			RetirementCounterField{
				"input_retirement_last_resource_generation",
				&render::temporal::PresentInputRetirementDiagnostics::
					lastResourceGeneration },
			RetirementCounterField{
				"input_retirement_last_required_fence",
				&render::temporal::PresentInputRetirementDiagnostics::
					lastRequiredFence },
			RetirementCounterField{
				"input_retirement_last_completed_fence",
				&render::temporal::PresentInputRetirementDiagnostics::
					lastCompletedFence },
			RetirementCounterField{
				"input_retirement_wait_cpu_us",
				&render::temporal::PresentInputRetirementDiagnostics::
					waitCpuMicroseconds }
		};

		constexpr std::array kCpuTimingFields{
			std::pair{ render::FrameGenerationCpuPhase::kLatencySleep,
				std::string_view{ "latency_sleep" } },
			std::pair{ render::FrameGenerationCpuPhase::kAcquirePresentInputs,
				std::string_view{ "acquire_present_inputs" } },
			std::pair{ render::FrameGenerationCpuPhase::kAllocatorFenceWait,
				std::string_view{ "allocator_fence_wait" } },
			std::pair{ render::FrameGenerationCpuPhase::kCopyRecord,
				std::string_view{ "copy_record" } },
			std::pair{ render::FrameGenerationCpuPhase::kPrepareFrame,
				std::string_view{ "prepare_frame" } },
			std::pair{ render::FrameGenerationCpuPhase::kSdkPresent,
				std::string_view{ "sdk_present" } },
			std::pair{ render::FrameGenerationCpuPhase::kCollectPresentStatus,
				std::string_view{ "collect_present_status" } }
		};

		void PublishCpuTimings(
			cs::telemetry::Sink& a_sink,
			const render::FrameGenerationCpuTimingCollector<>::Snapshot& a_snapshot)
		{
			for (const auto& [phase, name] : kCpuTimingFields) {
				const auto& timing = a_snapshot.phases[static_cast<std::size_t>(phase)];
				const std::string prefix = "cpu_wall_" + std::string(name);
				a_sink.Field(prefix + "_sample_count", timing.sampleCount)
					.Field(prefix + "_window_sample_count", timing.windowSampleCount)
					.Field(prefix + "_window_mean_ms", timing.windowMeanMilliseconds)
					.Field(prefix + "_window_max_ms", timing.windowMaxMilliseconds);
			}
		}

		void PublishRetirementDiagnostics(
			cs::telemetry::Sink& a_sink,
			const render::temporal::PresentInputRetirementDiagnostics& a_diagnostics,
			render::temporal::FrameGenerationMethod a_method)
		{
			using render::temporal::FrameGenerationMethod;
			const std::string_view mode = a_method == FrameGenerationMethod::kDLSSG ? "presenting_queue_order" : render::temporal::IsFsrFamily(a_method) ? "vendor_completion_fence" :
			                                                                                                                                               "none";
			a_sink.Field("input_retirement_mode", mode);
			for (const auto& field : kRetirementCounterFields) {
				a_sink.Field(field.name, (a_diagnostics.*field.value).load(std::memory_order_relaxed));
			}
			a_sink.Field("input_retirement_last_slot", a_diagnostics.lastSlot.load(std::memory_order_relaxed))
				.Field("input_retirement_last_acquire_queued_gpu_wait",
					a_diagnostics.lastAcquireQueuedGpuWait.load(std::memory_order_relaxed));
		}
	}  // namespace

	FrameGeneration* FrameGeneration::GetSingleton()
	{
		static FrameGeneration instance;
		return &instance;
	}

	void FrameGeneration::Load()
	{
		render::TemporalPipeline::Get().SetDetailedTracing(
			settings.detailedDiagnostics);
	}

	void FrameGeneration::OnRuntimeQuarantined(std::string_view a_phase, std::string_view a_reason) noexcept
	{
		render::TemporalPipeline::Get().Quarantine(
			render::temporal::FailureDomain::kFrameGeneration,
			std::string(a_phase) + ": " + std::string(a_reason));
	}

	void FrameGeneration::ApplyConfiguration()
	{
		render::TemporalPipeline::Get().SetDetailedTracing(settings.detailedDiagnostics);
		render::TemporalPipeline::Get().SubmitLiveConfiguration();
	}

	void FrameGeneration::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		auto& pipeline = render::TemporalPipeline::Get();
		const auto status = pipeline.GetStatus();
		const auto& antiLag2 = render::temporal::FindDiagnostics(
			status.latencyBackends, render::temporal::LatencyBackend::kAntiLag2);
		const auto diagnostics =
			pipeline.GetFrameGenerationDiagnostics(false);
		const auto fidelityFxCapabilities =
			pipeline.GetFidelityFXCapabilities();
		a_sink.Field("requested_enabled",
				  settings.frameGenerationMethod !=
					  static_cast<std::uint32_t>(Method::kOff))
			.Field("requested_method", settings.frameGenerationMethod)
			.Field("requested_method_name",
				MethodName(settings.frameGenerationMethod))
			.Field("requested_dlssg_mode", settings.dlssgMode)
			.Field("requested_dlssg_fixed_multiplier",
				settings.dlssgFixedMultiplier)
			.Field("requested_dlssg_dynamic_target_fps",
				settings.dlssgDynamicTargetFps)
			.Field("effective_enabled", status.effective.frameGenerationEnabled)
			.Field("effective_method",
				static_cast<std::uint8_t>(status.effective.frameGeneration))
			.Field("effective_dlssg_mode",
				static_cast<std::uint8_t>(
					status.effective.frameGenerationConfiguration.mode))
			.Field("effective_dlssg_fixed_multiplier",
				status.effective.frameGenerationConfiguration.fixedMultiplier)
			.Field("effective_dlssg_dynamic_target_fps",
				status.effective.frameGenerationConfiguration
					.dynamicTargetFrameRate)
			.Field("proxy_installed", status.session.proxyInstalled)
			.Field("ready", diagnostics.ready)
			.Field("active", diagnostics.active)
			.Field("inputs_captured", diagnostics.inputsCaptured)
			.Field("hudless_pending", diagnostics.hudlessPending)
			.Field("input_color_format",
				static_cast<std::int64_t>(diagnostics.inputColor.resourceFormat))
			.Field("input_transfer", TransferName(diagnostics.inputColor.transfer))
			.Field("last_alpha_conditioned", diagnostics.alphaConditioned)
			.Field("alpha_conditioned_captures", diagnostics.conditionedCaptures)
			.Field("raw_captures", diagnostics.rawCaptures)
			.Field("dispatches", diagnostics.dispatches)
			.Field("provider_reported_generated_frames", diagnostics.generatedFrames)
			.Field("provider_generated_frame_count_available",
				diagnostics.generatedFrameCountAvailable)
			.Field("provider_reported_presented_frames",
				diagnostics.providerPresentedFrames)
			.Field("provider_presented_frame_count_available",
				diagnostics.providerPresentedFrameCountAvailable)
			.Field("dlssg_capability_availability",
				static_cast<std::uint8_t>(
					diagnostics.capabilities.availability))
			.Field("dlssg_capability_current",
				diagnostics.capabilities.IsCurrent())
			.Field("dlssg_capability_query_failed",
				diagnostics.capabilities.configurationQueryFailed)
			.Field("dlssg_max_generated_frames",
				diagnostics.capabilities.maxGeneratedFrames)
			.Field("dlssg_max_multiplier",
				diagnostics.capabilities.maxGeneratedFrames ? diagnostics.capabilities.maxGeneratedFrames + 1 : 0)
			.Field("dlssg_dynamic_supported",
				diagnostics.capabilities.dynamicModeSupported)
			.Field("dlssg_vsync_support_available",
				diagnostics.capabilities.vsyncSupportAvailable)
			.Field("dlssg_vsync_enabled",
				diagnostics.capabilities.vsyncEnabled)
			.Field("dlssg_hardware_scheduling_required",
				diagnostics.capabilities.hardwareSchedulingRequired)
			.Field("dlssg_detected_driver_major",
				diagnostics.capabilities.detectedDriverMajor)
			.Field("dlssg_detected_driver_minor",
				diagnostics.capabilities.detectedDriverMinor)
			.Field("dlssg_detected_driver_build",
				diagnostics.capabilities.detectedDriverBuild)
			.Field("dlssg_required_driver_major",
				diagnostics.capabilities.requiredDriverMajor)
			.Field("dlssg_required_driver_minor",
				diagnostics.capabilities.requiredDriverMinor)
			.Field("dlssg_required_driver_build",
				diagnostics.capabilities.requiredDriverBuild)
			.Field("dlssg_custom_dynamic_target_ignored_by_vsync",
				status.effective.frameGenerationConfiguration.mode ==
						render::temporal::FrameGenerationMode::kDynamic &&
					status.effective.frameGenerationConfiguration
							.dynamicTargetFrameRate > 0.0f &&
					diagnostics.capabilities.vsyncEnabled)
			.Field("dlssg_provider_status",
				diagnostics.capabilities.providerStatus)
			.Field("dlssg_device_generation",
				diagnostics.capabilities.deviceGeneration)
			.Field("dlssg_display_generation",
				diagnostics.capabilities.displayGeneration)
			.Field("dlssg_sampled_device_generation",
				diagnostics.capabilities.sampledDeviceGeneration)
			.Field("dlssg_sampled_display_generation",
				diagnostics.capabilities.sampledDisplayGeneration)
			.Field("failures", diagnostics.failures)
			.Field("camera_valid", diagnostics.cameraValid)
			.Field("camera_frame_delta", diagnostics.cameraFrameDelta)
			.Field("camera_fov_degrees", diagnostics.cameraFovDegrees)
			.Field("frame_phase", static_cast<std::uint8_t>(status.framePhase))
			.Field("real_frame", status.realFrame)
			.Field("engine_frame", status.engineFrame)
			.Field("latency_hooks_installed", status.latencyHooksInstalled)
			.Field("latency_sdk_active", status.latencySdkActive)
			.Field("latency_phase", static_cast<std::uint8_t>(status.latencyPhase))
			.Field("latency_backend", static_cast<std::uint8_t>(status.latencyBackend))
			.Field("antilag2_enabled", antiLag2.effective.mode != render::temporal::LatencyMode::kOff)
			.Field("antilag2_initialize_result", antiLag2.initializeResult)
			.Field("antilag2_frame_type_tagging", antiLag2.frameTypeTagging)
			.Field("antilag2_updates", antiLag2.sleepCalls)
			.Field("antilag2_update_failures", antiLag2.sleepFailures)
			.Field("antilag2_last_update_result", antiLag2.lastCallResult)
			.Field("antilag2_end_of_frame_marks", antiLag2.markersDelivered)
			.Field("refresh_rate", status.refreshRate)
			.Field("frame_slot", status.frameSlot)
			.Field("present_attempts", status.presentAttempts)
			.Field("reset_epoch_requested", status.frameGenerationResetRequested)
			.Field("reset_epoch_consumed", status.frameGenerationResetConsumed)
			.Field("trace_sequence", status.traceSequence)
			.Field("trace_entries", status.traceEntryCount)
			.Field("pending_restart", status.pending.required)
			.Field("failure", status.failure);
		fidelityFxCapabilities.fsr4FrameGeneration.CollectTelemetry(a_sink, "fsr4_mlfg_", true);
		a_sink.Field("cpu_phase_timings_available", diagnostics.cpuTiming.available)
			.Field("last_fg_frame_time_input_available",
				diagnostics.cpuTiming.frameTimeInputAvailable)
			.Field("last_fg_frame_time_input_ms",
				diagnostics.cpuTiming.lastFrameTimeInputMilliseconds);
		PublishRetirementDiagnostics(
			a_sink, pipeline.GetInputRetirementDiagnostics(), status.effective.frameGeneration);
		PublishCpuTimings(a_sink, diagnostics.cpuTiming);
	}

	std::span<const FeatureDebugView>
	FrameGeneration::GetDebugViews() const noexcept
	{
		static constexpr std::array views{
			FeatureDebugView{ .id = "hudless_color",
				.label = "HUD-less color",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider =
					[](const Feature& a_feature) {
						return static_cast<const FrameGeneration&>(
							a_feature)
			                .GetDebugTexture(render::FrameGenerationDebugResource::kHudless);
					} },
			FeatureDebugView{ .id = "final_color",
				.label = "Final color",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider =
					[](const Feature& a_feature) {
						return static_cast<const FrameGeneration&>(
							a_feature)
			                .GetDebugTexture(render::FrameGenerationDebugResource::kFinal);
					} },
			FeatureDebugView{ .id = "conditioned_depth",
				.label = "FG-conditioned depth",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider =
					[](const Feature& a_feature) {
						return static_cast<const FrameGeneration&>(
							a_feature)
			                .GetDebugTexture(render::FrameGenerationDebugResource::kDepth);
					} },
			FeatureDebugView{ .id = "conditioned_motion",
				.label = "FG-conditioned motion",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider = [](const Feature& a_feature) {
					return static_cast<const FrameGeneration&>(a_feature)
			            .GetDebugTexture(render::FrameGenerationDebugResource::kMotion);
				} }
		};
		return views;
	}

	void FrameGeneration::OnDebugViewSelected(std::uint32_t) noexcept
	{
		render::TemporalPipeline::Get().Renderer().FrameGenerationSnapshot().Select(GetDebugView());
	}

	FeatureDebugTexture FrameGeneration::GetDebugTexture(render::FrameGenerationDebugResource a_view) const
	{
		return render::TemporalPipeline::Get()
		    .Renderer()
		    .GetFrameGenerationDebugTexture(a_view);
	}

	void FrameGeneration::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		const Settings defaults = _live.DefaultSettings();
		auto& pipeline = render::TemporalPipeline::Get();
		const auto status = pipeline.GetStatus();
		const auto dlssCapabilities =
			pipeline.GetFrameGenerationCapabilities();
		const auto fidelityFx = pipeline.GetFidelityFXCapabilities();
		const auto availability = [&](std::uint32_t a_method) {
			return render::temporal::presentation::Describe(
				static_cast<render::temporal::FrameGenerationMethod>(
					a_method),
				status,
				dlssCapabilities,
				fidelityFx);
		};
		const auto methodOption = [&](std::uint32_t a_method) {
			const auto methodAvailability = availability(a_method);
			return ui::Option<std::uint32_t>{
				a_method,
				render::temporal::presentation::OptionLabel(
					MethodName(a_method), methodAvailability),
				methodAvailability.Selectable()
			};
		};
		const std::array methods{
			methodOption(0),
			methodOption(1),
			methodOption(2),
			methodOption(3)
		};
		if (const ui::Section section{ "frame-generation-method", { .title = "Frame Generation" } }; section) {
			ui::Text("Needs windowed or borderless mode. Exclusive fullscreen turns it off.", { .tone = ui::Tone::kDisabled, .wrap = true });
			if (status.refreshRate > 0.0) {
				// Windows reports 119.88 Hz modes as 119.
				constexpr double kLowRefreshRate = 119.0;
				ui::DrawTextField({ "detected_refresh_rate", { .label = "Detected refresh rate" } }, std::format("{:.0f} Hz", status.refreshRate));
				if (status.refreshRate < kLowRefreshRate) {
					ui::Text("Below 120 Hz, VSync halves the real frame rate. Turn VSync off to avoid this.",
						{ .tone = ui::Tone::kWarning, .wrap = true });
				}
			}
			field.Choice(&Settings::frameGenerationMethod, methods, { .label = "Method" });
			const auto selected = availability(_live.Draft().frameGenerationMethod);
			if (!selected.action.empty())
				ui::Text(selected.action, { .tone = ui::Tone::kWarning, .wrap = true });

			if (_live.Draft().frameGenerationMethod ==
					static_cast<std::uint32_t>(Method::kDLSSG) &&
				selected.kind != render::temporal::presentation::AvailabilityKind::kUnavailable) {
				constexpr std::uint32_t kDynamicChoice = 1;
				const auto currentGeneration =
					_live.Draft().dlssgMode == 1 ? kDynamicChoice : _live.Draft().dlssgFixedMultiplier;
				std::vector<ui::Option<std::uint32_t>>
					generationOptions;
				const bool capabilitiesCurrent =
					dlssCapabilities.availability ==
						render::temporal::CapabilityAvailability::kSupported &&
					dlssCapabilities.IsCurrent();
				// Outside a DLSS-G session nothing is probed; the launch validates.
				constexpr std::uint32_t kUnprobedMaxGenerated = 3;
				const bool capabilitiesUnprobed =
					status.session.activeFg != render::temporal::FrameGenerationMethod::kDLSSG &&
					dlssCapabilities.availability != render::temporal::CapabilityAvailability::kUnsupported &&
					!dlssCapabilities.configurationQueryFailed;
				const std::uint32_t knownMaxGenerated = capabilitiesCurrent ? dlssCapabilities.maxGeneratedFrames : capabilitiesUnprobed ? kUnprobedMaxGenerated :
				                                                                                                                           0u;
				if (knownMaxGenerated > 0) {
					const auto maxGeneratedFrames = std::min(
						knownMaxGenerated,
						std::numeric_limits<std::uint32_t>::max() - 1);
					generationOptions.reserve(maxGeneratedFrames + 1);
					for (std::uint32_t generated = 1;
						generated <= maxGeneratedFrames;
						++generated) {
						const auto multiplier = generated + 1;
						generationOptions.push_back(
							{ multiplier, std::format("{}x", multiplier) });
					}
				}
				const bool currentFixedSupported =
					_live.Draft().dlssgMode == 0 &&
					_live.Draft().dlssgFixedMultiplier >= 2 &&
					_live.Draft().dlssgFixedMultiplier - 1 <= knownMaxGenerated;
				if (_live.Draft().dlssgMode == 0 &&
					!currentFixedSupported) {
					const auto reason = capabilitiesCurrent                       ? std::format(
																						"runtime maximum is {}x",
																						dlssCapabilities.maxGeneratedFrames + 1) :
					                    dlssCapabilities.configurationQueryFailed ? std::string("runtime capability check failed") :
					                                                                std::string("checking availability");
					generationOptions.insert(
						generationOptions.begin(),
						{ _live.Draft().dlssgFixedMultiplier,
							std::format(
								"{}x: {}",
								_live.Draft().dlssgFixedMultiplier,
								reason),
							false });
				}
				const bool dynamicSupported =
					capabilitiesUnprobed ||
					(capabilitiesCurrent && dlssCapabilities.dynamicModeSupported);
				std::string dynamicReason;
				if (!dynamicSupported) {
					dynamicReason = dlssCapabilities.configurationQueryFailed ? "runtime capability check failed" : capabilitiesCurrent ? "not supported by this runtime" :
					                                                                                                                      "checking availability";
				}
				generationOptions.push_back(
					{ kDynamicChoice,
						dynamicSupported ? "Dynamic" : std::format("Dynamic: {}", dynamicReason),
						dynamicSupported });
				const auto enabledOptions = std::ranges::count_if(
					generationOptions,
					[](const auto& a_option) {
						return a_option.enabled;
					});
				if (enabledOptions == 1 &&
					currentGeneration == 2 &&
					generationOptions.front().value == 2 &&
					generationOptions.front().enabled) {
					ui::DrawTextField({ "dlssg_generation", { .label = "Generation" } }, "2x");
				} else {
					// One dropdown over the mode and the fixed multiplier.
					auto generation = currentGeneration;
					const auto defaultGeneration =
						defaults.dlssgMode == 1 ? kDynamicChoice : defaults.dlssgFixedMultiplier;
					if (edit.Apply(ui::EditChoice(
							{ "dlssg_generation", { .label = "Generation", .help = "Frames shown per real frame. Dynamic adjusts it to reach your target." } },
							generation, defaultGeneration, std::span<const ui::Option<std::uint32_t>>{ generationOptions }))) {
						if (generation == kDynamicChoice) {
							field.Values().dlssgMode = 1;
						} else {
							field.Values().dlssgMode = 0;
							field.Values().dlssgFixedMultiplier = generation;
						}
					}
				}

				if (_live.Draft().dlssgMode == 1) {
					const std::uint32_t currentTarget =
						_live.Draft().dlssgDynamicTargetFps > 0.0f ? 1u : 0u;
					static const std::array targets{
						ui::Option<std::uint32_t>{ 0, "Display refresh" },
						ui::Option<std::uint32_t>{ 1, "Custom" }
					};
					auto targetKind = currentTarget;
					const std::uint32_t defaultTarget = defaults.dlssgDynamicTargetFps > 0.0f ? 1u : 0u;
					if (edit.Apply(ui::EditChoice(
							{ "dlssg_dynamic_target", { .label = "Dynamic target", .help = "The frame rate Dynamic aims for. Pick your display's refresh rate or your own number." } },
							targetKind, defaultTarget, std::span<const ui::Option<std::uint32_t>>{ targets }))) {
						field.Values().dlssgDynamicTargetFps =
							targetKind == 0 ? 0.0f : 60.0f;
					}
					if (_live.Draft().dlssgDynamicTargetFps > 0.0f) {
						float customTarget =
							_live.Draft().dlssgDynamicTargetFps;
						const auto input = ui::DrawActionField(
							{ "dlssg_dynamic_target_fps", { .label = "Custom target FPS", .help = "In FPS. Ignored while VSync is on." } },
							[&] { return ui::Numeric("value", customTarget); });
						if (edit.Apply(input)) {
							if (std::isfinite(customTarget) &&
								customTarget > 0.0f) {
								field.Values().dlssgDynamicTargetFps =
									customTarget;
							} else {
								Menu::ShowToast(
									"Custom target must be a finite positive number.",
									4.0f,
									dmui::Severity::kInfo,
									std::string(GetDisplayName()));
							}
						}
						if (dlssCapabilities.vsyncEnabled) {
							ui::Text("VSync is enabled; DLSS ignores the custom target.", { .tone = ui::Tone::kDisabled, .wrap = true });
						}
					}
				}
			}

			{
				// Off waits for a restart, so a running method still reads these.
				const ui::Disabled off{ _live.Draft().frameGenerationMethod == static_cast<std::uint32_t>(Method::kOff) &&
										!status.effective.frameGenerationEnabled };
				field(&Settings::frameGenerationAllowInMenus, { .label = "Allow in menus" });
				field(&Settings::frameGenerationInterpolateUi, { .label = "Interpolate UI" });
				field(&Settings::frameLimitMode, { .label = "Match refresh rate" });
			}

			// The startup fallback repeats the action shown under Method.
			if (status.pending.required &&
				(selected.action.empty() || status.pending.reason != status.session.frameGenerationFallback)) {
				ui::Text(status.pending.reason, { .wrap = true });
			}
		}
	}

	void FrameGeneration::DrawDebug()
	{
		settings::SettingsEdit edit{ *this };
		auto& pipeline = render::TemporalPipeline::Get();
		const auto currentStatus = pipeline.GetStatus();
		const auto dlssCapabilities =
			pipeline.GetFrameGenerationCapabilities();
		const auto diagnostics =
			pipeline.GetFrameGenerationDiagnostics();
		edit.Bind(_live)(&Settings::detailedDiagnostics, { .label = "Detailed diagnostics" });
		const auto yesNo = [](bool a_value) { return a_value ? "yes" : "no"; };
		ui::DrawTextField({ "fg-ready", { .label = "Ready" } }, yesNo(diagnostics.ready));
		ui::DrawTextField({ "fg-active", { .label = "Active" } }, yesNo(diagnostics.active));
		ui::DrawTextField({ "fg-dispatches", { .label = "Dispatches" } }, std::to_string(diagnostics.dispatches));
		ui::DrawTextField({ "fg-failures", { .label = "Failures" } }, std::to_string(diagnostics.failures));
		if (diagnostics.generatedFrameCountAvailable)
			ui::DrawTextField({ "fg-generated-frames", { .label = "Provider generated frames" } }, std::to_string(diagnostics.generatedFrames));
		ui::DrawTextField({ "fg-dlssg", { .label = "DLSS-G" } },
			std::format("{} | current: {} | max generation: {}x | dynamic: {} | status: {}",
				AvailabilityName(dlssCapabilities.availability),
				yesNo(dlssCapabilities.IsCurrent()),
				dlssCapabilities.maxGeneratedFrames ? dlssCapabilities.maxGeneratedFrames + 1 : 0,
				yesNo(dlssCapabilities.dynamicModeSupported),
				dlssCapabilities.providerStatus));
		if (currentStatus.pending.required)
			ui::DrawTextField({ "fg-restart-required", { .label = "Restart required" } }, currentStatus.pending.reason, ui::Tone::kWarning);
		if (!currentStatus.failure.empty() && currentStatus.failure != currentStatus.pending.reason)
			ui::Text(currentStatus.failure, { .tone = ui::Tone::kDisabled, .wrap = true });
		Upscaling::DrawDebugSnapshotRefresh(pipeline.Renderer().FrameGenerationSnapshot());
	}

	namespace
	{
		cs::AutoRegister<FrameGeneration> _autoRegister;
	}  // namespace
}  // namespace cs::features
