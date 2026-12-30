#include "Upscaling.h"
#include "Render/RayReconstruction.h"
#include "Streamline.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <vector>

#include <DearModdingUI/Client.h>

#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/RenderHooks.h"
#include "Render/SharedData.h"
#include "Render/TemporalPipeline.h"
#include "Render/TemporalPresentation.h"
#include "Render/TemporalRenderer.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "Utils/DirectoryScan.h"
#include "Utils/FileVersion.h"
#include "Utils/PathUtf8.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.upscaling");

		std::string_view MethodName(std::uint32_t a_method) noexcept
		{
			return render::temporal::presentation::Name(
				static_cast<render::temporal::SuperResolutionMethod>(a_method));
		}

		struct InstalledDll
		{
			std::string name;
			std::string version;
			bool fidelityFx = false;
		};

		const std::vector<InstalledDll>& InstalledDlls()
		{
			// Loaded at startup, so one scan serves the session.
			static const auto dlls = [] {
				std::vector<InstalledDll> found;
				std::error_code error;
				util::ForEachDirectoryEntry(Streamline::PluginDir, error, [&](const auto& a_entry) {
					if (a_entry.path().extension() != L".dll")
						return;
					const auto version = util::ReadFileVersion(a_entry.path());
					auto name = util::PathToUtf8(a_entry.path().filename());
					const bool fidelityFx = name.contains("fidelityfx");
					found.push_back({ std::move(name), version ? version->ToString() : "unknown", fidelityFx });
				});
				if (error)
					L->warn("Could not list the DLSS and FSR DLLs: {}", error.message());
				std::ranges::sort(found, {}, &InstalledDll::name);
				return found;
			}();
			return dlls;
		}

		void DrawInstalledDlls(const char* a_title, bool a_fidelityFx)
		{
			dmui::ui::Text("%s", a_title);
			for (const auto& dll : InstalledDlls()) {
				if (dll.fidelityFx == a_fidelityFx)
					dmui::ui::TextDisabled("%s  %s", dll.name.c_str(), dll.version.c_str());
			}
		}
	}

	Upscaling* Upscaling::GetSingleton()
	{
		static Upscaling instance;
		return &instance;
	}

	void Upscaling::SubmitConfiguration()
	{
		render::TemporalPipeline::Get().SubmitLiveConfiguration();
	}

	namespace
	{
		ID3D11PixelShader* SelectZPrepassAlphaPS() noexcept
		{
			return Upscaling::GetSingleton()->GetZPrepassAlphaPS();
		}
	}

	ID3D11PixelShader* Upscaling::GetZPrepassAlphaPS() const noexcept
	{
		return render::GetMainViewMipBias() != 0.0f ? _zPrepassAlphaPS.get() : nullptr;
	}

	void Upscaling::OnD3D11Ready(IDXGIAdapter*, ID3D11Device*)
	{
		_zPrepassAlphaPS = cs::util::CompilePixelShader("Upscaling/ZPrepassAlpha.PS", L"Data\\Shaders\\ZPrePass.hlsl", { { "ALPHA_TEST", "" } });
		if (!_zPrepassAlphaPS) {
			FailLoad("Upscaling could not compile the biased Z-prepass alpha-test pixel shader");
			return;
		}
	}

	void Upscaling::Load()
	{
		if (!cs::engine::RegisterAlphaTestZPrepassPixelShader(&SelectZPrepassAlphaPS)) {
			FailLoad("Upscaling needs the alpha-test Z-prepass draw hook to bias its alpha test");
		}
		for (const auto& [name, provider] : _shaderContributions) {
			if (!cs::engine::RegisterFeatureShaderBindings(name, *provider)) {
				FailLoad(std::format("Upscaling could not register its {} shader define", name));
			}
		}
	}

	bool Upscaling::ValidateShaderInjections(std::string& a_error)
	{
		return std::ranges::all_of(_shaderContributions, [&](const auto& a_contribution) {
			return cs::engine::ValidateShaderInjectionRoutes(a_contribution.name, a_error);
		});
	}

	void Upscaling::OnRuntimeQuarantined(std::string_view a_phase, std::string_view a_reason) noexcept
	{
		render::TemporalPipeline::Get().Quarantine(
			render::temporal::FailureDomain::kSuperResolution,
			std::string(a_phase) + ": " + std::string(a_reason));
	}

	void Upscaling::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		auto& pipeline = render::TemporalPipeline::Get();
		const auto status = pipeline.GetStatus();
		const auto fidelityFx = pipeline.GetFidelityFXCapabilities();
		const auto availability = [&](std::uint32_t a_method) {
			return render::temporal::presentation::Describe(
				static_cast<render::temporal::SuperResolutionMethod>(a_method),
				status,
				fidelityFx);
		};
		const auto methodOption = [&](std::uint32_t a_method,
									  std::string_view a_key) {
			const auto methodAvailability = availability(a_method);
			return dmui::ChoiceOption<std::uint32_t>{
				a_method,
				render::temporal::presentation::OptionLabel(
					MethodName(a_method), methodAvailability),
				std::string(a_key),
				methodAvailability.Selectable()
			};
		};
		const std::array methods{
			methodOption(0, "off"),
			methodOption(1, "taa"),
			methodOption(2, "fsr-3"),
			methodOption(3, "dlss"),
			methodOption(4, "fsr-4")
		};
		if (const ui::Section section{ "upscaling-super-resolution", "Super Resolution" }; section) {
			dmui::ui::TextDisabled("DLSS and FSR require windowed or borderless mode; exclusive fullscreen uses TAA.");
			field.Choice(&Settings::upscaleMethod, methods, { .label = "Method" });

			constexpr auto kMaxExtent = Streamline::kMaxDLSSOutputExtent;
			const auto& output = status.display.output;
			if (_live.Draft().upscaleMethod == static_cast<std::uint32_t>(render::temporal::SuperResolutionMethod::kDLSS) &&
				(output.width > kMaxExtent || output.height > kMaxExtent)) {
				const auto& warning = dmui::ui::GetThemeColors().warning;
				dmui::ui::TextColored(warning, "The resolution %ux%u is above the DLSS maximum of %ux%u.",
					output.width, output.height, kMaxExtent, kMaxExtent);
				dmui::ui::TextColored(warning, "DLSS will not work. Lower the resolution or pick another method.");
			}

			const bool externalMethod =
				render::temporal::IsExternalUpscaler(static_cast<render::temporal::SuperResolutionMethod>(_live.Draft().upscaleMethod));
			if (externalMethod) {
				const std::array qualityModes{
					dmui::ChoiceOption<std::uint32_t>{
						0,
						_live.Draft().upscaleMethod ==
								static_cast<std::uint32_t>(
									render::temporal::SuperResolutionMethod::kDLSS) ?
							"DLAA" :
							"Native AA",
						"native-aa" },
					dmui::ChoiceOption<std::uint32_t>{ 1, "Quality", "quality" },
					dmui::ChoiceOption<std::uint32_t>{ 2, "Balanced", "balanced" },
					dmui::ChoiceOption<std::uint32_t>{
						3, "Performance", "performance" },
					dmui::ChoiceOption<std::uint32_t>{
						4, "Ultra Performance", "ultra-performance" }
				};
				field.Choice(&Settings::qualityMode, qualityModes, { .label = "Quality" });

				if (_live.Draft().upscaleMethod ==
					static_cast<std::uint32_t>(render::temporal::SuperResolutionMethod::kDLSS)) {
					// One slider over the enable flag and strength; zero turns it off.
					const Settings defaults = _live.DefaultSettings();
					float sharpness = _live.Draft().sharpnessEnabledDLSS ? _live.Draft().sharpnessDLSS : 0.0f;
					const float defaultSharpness = defaults.sharpnessEnabledDLSS ? defaults.sharpnessDLSS : 0.0f;
					const auto sharpnessRange = render::temporal::kSchema.EditRange(&Settings::sharpnessDLSS);
					if (edit.Apply(ui::EditSetting(
							{ "sharpness_dlss", { .label = "Sharpening", .help = "DLSS sharpening strength; 0 turns sharpening off." } },
							sharpness, defaultSharpness, sharpnessRange))) {
						auto& draft = field.Values();
						draft.sharpnessEnabledDLSS = sharpness > 0.0f;
						if (draft.sharpnessEnabledDLSS) {
							draft.sharpnessDLSS = sharpness;
						}
					}
				} else {
					field(&Settings::sharpnessFSR, { .label = "Sharpening" });
				}
				if (_live.Draft().upscaleMethod ==
					static_cast<std::uint32_t>(render::temporal::SuperResolutionMethod::kDLSS)) {
					static const std::array presets{
						dmui::ChoiceOption<std::uint32_t>{
							0, "NVIDIA default", "default" },
						dmui::ChoiceOption<std::uint32_t>{ 1, "J", "j" },
						dmui::ChoiceOption<std::uint32_t>{ 2, "K", "k" },
						dmui::ChoiceOption<std::uint32_t>{ 3, "L", "l" },
						dmui::ChoiceOption<std::uint32_t>{ 4, "M", "m" }
					};
					field.Choice(&Settings::presetDLSS, presets, { .label = "DLSS preset" });
					if (render::temporal::ray_reconstruction::IsSupported()) {
						static const std::array rrPresets{
							dmui::ChoiceOption<std::uint32_t>{ 0, "NVIDIA default", "default" },
							dmui::ChoiceOption<std::uint32_t>{ 1, "D", "d" },
							dmui::ChoiceOption<std::uint32_t>{ 2, "E", "e" },
							dmui::ChoiceOption<std::uint32_t>{ 3, "F", "f" }
						};
						field.Choice(&Settings::presetDLSSRR, rrPresets,
							{ .label = "Ray Reconstruction preset", .help = "Used while Path Tracing's denoiser is DLSS Ray Reconstruction." });
					}
				}
			}

			const auto effectiveName =
				render::temporal::presentation::Name(status.effective.superResolution);
			const auto selectedName = MethodName(_live.Draft().upscaleMethod);
			const auto selectedAvailability = availability(_live.Draft().upscaleMethod);
			if (status.transitionInFlight) {
				dmui::ui::TextDisabled(
					"Switching to %.*s...",
					static_cast<int>(selectedName.size()),
					selectedName.data());
			} else if (selectedAvailability.kind !=
					   render::temporal::presentation::AvailabilityKind::kAvailable) {
				dmui::ui::TextWrapped(
					"%s %.*s remains active.",
					selectedAvailability.reason.c_str(),
					static_cast<int>(effectiveName.size()),
					effectiveName.data());
			} else if (status.effective.superResolution !=
						   static_cast<render::temporal::SuperResolutionMethod>(
							   _live.Draft().upscaleMethod) &&
					   !status.failure.empty()) {
				dmui::ui::TextWrapped(
					"Could not activate %.*s. %.*s remains active; see Debug.",
					static_cast<int>(selectedName.size()),
					selectedName.data(),
					static_cast<int>(effectiveName.size()),
					effectiveName.data());
			}
		}

		if (const ui::Section section{ "upscaling-latency", "Latency" }; section) {
			using render::temporal::LatencyBackend;
			using render::temporal::LatencyUnavailableReason;
			const auto& latency = status.latency;
			const bool reflexActive = status.latencyBackend == LatencyBackend::kReflex;
			const bool dlssgForcesLatency =
				status.effective.frameGenerationEnabled &&
				status.effective.frameGeneration ==
					render::temporal::FrameGenerationMethod::kDLSSG;
			const char* latencyStatus = "Unavailable on this GPU or driver";
			switch (status.latencyBackend) {
			case LatencyBackend::kReflex:
				latencyStatus = dlssgForcesLatency ?
				                    "Using NVIDIA Reflex, forced on by DLSS Frame Generation" :
				                    "Using NVIDIA Reflex";
				break;
			case LatencyBackend::kAntiLag2:
				latencyStatus = "Using AMD Radeon Anti-Lag 2 (Experimental)";
				break;
			case LatencyBackend::kNone:
				switch (latency.unavailableReason) {
				case LatencyUnavailableReason::kPresentationFailed:
					latencyStatus = "Inactive because Direct3D 12 presentation failed";
					break;
				case LatencyUnavailableReason::kUpdateFailing:
					latencyStatus = "The driver is rejecting Anti-Lag 2 updates";
					break;
				case LatencyUnavailableReason::kNone:
					if (_live.Draft().latencyReduction == 0) {
						latencyStatus = "Turn Latency Reduction on to detect a supported backend";
					}
					break;
				case LatencyUnavailableReason::kUnsupportedAdapter:
				case LatencyUnavailableReason::kInitializeFailed:
					break;
				}
				break;
			}
			dmui::ui::TextDisabled("%s", latencyStatus);
			const std::array reductions{
				dmui::ChoiceOption<std::uint32_t>{ 0, "Off", "off" },
				dmui::ChoiceOption<std::uint32_t>{ 1, "On", "on" },
				dmui::ChoiceOption<std::uint32_t>{ 2, "On + Boost", "on-boost", reflexActive }
			};
			field.Choice(&Settings::latencyReduction, reductions, { .label = "Latency Reduction" });
			field(&Settings::latencyFpsLimitEnabled, { .label = "Frame Rate Limit" });
			dmui::ui::BeginDisabled(!_live.Draft().latencyFpsLimitEnabled);
			field(&Settings::latencyFpsLimit, { .label = "Limit", .help = "Real frames per second, before frame generation.", .format = "%.0f" });
			dmui::ui::EndDisabled();
			dmui::ui::BeginDisabled(!status.latency.markersAvailable);
			field(&Settings::latencyUseMarkers, { .label = "Use Markers To Optimize" });
			dmui::ui::EndDisabled();
		}
	}

	void Upscaling::DrawDebug()
	{
		settings::SettingsEdit edit{ *this };
		auto& pipeline = render::TemporalPipeline::Get();
		const auto currentStatus = pipeline.GetStatus();
		const auto [renderWidth, renderHeight] =
			pipeline.Renderer().GetRenderSize();
		const auto effectiveName =
			render::temporal::presentation::Name(
				currentStatus.effective.superResolution);

		static const std::array logLevels{
			dmui::ChoiceOption<std::uint32_t>{ 0, "Off", "off" },
			dmui::ChoiceOption<std::uint32_t>{
				1, "Default", "default" },
			dmui::ChoiceOption<std::uint32_t>{
				2, "Verbose", "verbose" }
		};
		edit.Bind(_live)
			.Choice(&Settings::streamlineLogLevel, logLevels, { .label = "Streamline logging" });
		const auto [scale, ready] = pipeline.Renderer().GetReadiness();
		dmui::ui::TextDisabled(
			"Render: %ux%u -> %ux%u (%.0f%%) | resources: %s",
			renderWidth,
			renderHeight,
			currentStatus.display.output.width,
			currentStatus.display.output.height,
			static_cast<double>(scale) * 100.0,
			ready ? "ready" : "not ready");
		dmui::ui::TextDisabled(
			"Requested: %.*s | effective: %.*s",
			static_cast<int>(MethodName(settings.upscaleMethod).size()),
			MethodName(settings.upscaleMethod).data(),
			static_cast<int>(effectiveName.size()),
			effectiveName.data());
		if (currentStatus.pending.required)
			dmui::ui::TextDisabled(
				"Restart required: %s",
				currentStatus.pending.reason.c_str());
		if (!currentStatus.failure.empty())
			dmui::ui::TextDisabled(
				"%s",
				currentStatus.failure.c_str());
		DrawInstalledDlls("DLSS (Streamline) DLLs", false);
		DrawInstalledDlls("FSR (FidelityFX) DLLs", true);
		DrawDebugSnapshotRefresh(pipeline.Renderer().SuperResolutionSnapshot());
	}

	void Upscaling::DrawDebugSnapshotRefresh(render::DebugSnapshotChannel& a_snapshot)
	{
		if (!a_snapshot.HasSelection())
			return;
		if (dmui::ui::Button("Refresh snapshot"))
			a_snapshot.Refresh();
		if (a_snapshot.Pending())
			dmui::ui::TextDisabled("Refresh pending; the previous snapshot remains visible.");
	}

	void Upscaling::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		render::TemporalPipeline::Get().Renderer().CollectTelemetry(a_sink);
		const auto capabilities =
			render::TemporalPipeline::Get()
				.GetFidelityFXCapabilities();
		const auto status = render::TemporalPipeline::Get().GetStatus();
		const auto latency = render::temporal::FindDiagnostics(
			status.latencyBackends, render::temporal::LatencyBackend::kReflex);
		a_sink
			.Field("reflex_available", latency.available)
			.Field("reflex_low_latency_available", latency.lowLatencyAvailable)
			.Field("reflex_latency_report_available", latency.latencyReportAvailable)
			.Field("reflex_mode", static_cast<std::uint8_t>(latency.effective.mode))
			.Field("reflex_frame_limit_us", latency.effective.frameLimitUs)
			.Field("reflex_use_markers", latency.effective.useMarkers)
			.Field("reflex_sleep_calls", latency.sleepCalls)
			.Field("reflex_sleep_failures", latency.sleepFailures)
			.Field("reflex_marker_failures", latency.markerFailures)
			.Field("reflex_report_frame", latency.reportFrame)
			.Field("reflex_simulation_to_present_us", latency.simulationToPresentUs)
			.Field("reflex_gpu_frame_time_us", latency.gpuFrameTimeUs)
			.Field("latency_pauses", status.latency.pauses)
			.Field("frame_limit_us", status.frameLimitUs)
			.Field("frame_limited_by_timer", status.frameLimitedByTimer);
		capabilities.fsr4SuperResolution.CollectTelemetry(a_sink, "fsr4_", false);
	}
	std::span<const FeatureDebugView> Upscaling::GetDebugViews() const noexcept
	{
		return render::TemporalPipeline::Get().Renderer().GetDebugViews();
	}
	void Upscaling::OnDebugViewSelected(std::uint32_t) noexcept
	{
		render::TemporalPipeline::Get().Renderer().SuperResolutionSnapshot().Select(GetDebugView());
	}

	namespace
	{
		cs::AutoRegister<Upscaling> _autoRegister;
	}
}
