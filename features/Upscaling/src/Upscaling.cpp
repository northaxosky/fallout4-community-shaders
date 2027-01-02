#include "Upscaling.h"
#include "Render/RayReconstruction.h"
#include "Streamline.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "Log.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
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

		using QualityScales = std::array<float, 5>;

		// The share of the output width each quality preset renders; 0 is unknown.
		const QualityScales& GetQualityScales(render::temporal::SuperResolutionMethod a_method, render::Extent a_output)
		{
			auto& pipeline = render::TemporalPipeline::Get();
			const auto key = std::tuple{ a_method, a_output, pipeline.IsSuperResolutionAdmitted(a_method) };
			// The provider remembers one size, and the renderer needs it each frame.
			static std::optional<std::remove_const_t<decltype(key)>> queried;
			static QualityScales scales;
			if (queried == key)
				return scales;
			queried = key;
			for (std::uint32_t mode = 0; mode < scales.size(); ++mode) {
				const auto size = pipeline.QuerySuperResolutionRenderSize(
					a_method, { .outputWidth = a_output.width, .outputHeight = a_output.height, .qualityMode = mode });
				scales[mode] = size.Succeeded() ? static_cast<float>(size.renderWidth) / static_cast<float>(a_output.width) : 0.0f;
			}
			return scales;
		}

		// Why no latency backend runs.
		std::string DescribeLatencyFailure(const render::TemporalPipelineStatus& a_status, bool a_requested)
		{
			using Reason = render::temporal::LatencyUnavailableReason;
			const auto failed = std::ranges::find_if(a_status.latencyBackends, [](const auto& a_backend) {
				const auto reason = a_backend.diagnostics.unavailableReason;
				return reason != Reason::kNone && reason != Reason::kUnsupportedAdapter;
			});
			if (failed == a_status.latencyBackends.end()) {
				// Anti-Lag 2 starts only once latency reduction is on.
				if (!a_requested)
					return "Turn Latency Reduction on to detect a supported backend";
				return a_status.latency.unavailableReason == Reason::kUnsupportedAdapter ? "Not supported by this GPU or driver" : "Not running";
			}
			const auto name = render::temporal::Name(failed->backend);
			switch (failed->diagnostics.unavailableReason) {
			case Reason::kPresentationFailed:
				return "Inactive because Direct3D 12 presentation failed";
			case Reason::kUpdateFailing:
				return std::format("The driver is rejecting {} updates", name);
			default:
				break;
			}
			// Only frame generation sessions reach Reflex through these.
			if (failed->backend == render::temporal::LatencyBackend::kReflex &&
				a_status.session.activeFg != render::temporal::FrameGenerationMethod::kOff) {
				for (const std::string_view dll : { "sl.reflex.dll", "sl.pcl.dll" }) {
					if (!std::ranges::contains(InstalledDlls(), dll, &InstalledDll::name))
						return std::format("{} is missing. Reinstall Community Shaders.", dll);
				}
			}
			return std::format("{} could not start. See FO4CommunityShaders.log.", name);
		}

		void DrawInstalledDlls(const char* a_title, bool a_fidelityFx)
		{
			ui::Text(a_title);
			for (const auto& dll : InstalledDlls()) {
				if (dll.fidelityFx == a_fidelityFx)
					ui::DrawTextField({ dll.name, { .label = dll.name } }, dll.version);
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
			methodOption(3),
			methodOption(4)
		};
		if (const ui::Section section{ "upscaling-super-resolution", { .title = "Super Resolution" } }; section) {
			ui::Text("DLSS and FSR need windowed or borderless mode. Exclusive fullscreen uses TAA.", { .tone = ui::Tone::kDisabled, .wrap = true });
			field.Choice(&Settings::upscaleMethod, methods, { .label = "Method" });

			constexpr auto kMaxExtent = Streamline::kMaxDLSSOutputExtent;
			const auto& output = status.display.output;
			if (_live.Draft().upscaleMethod == static_cast<std::uint32_t>(render::temporal::SuperResolutionMethod::kDLSS) &&
				(output.width > kMaxExtent || output.height > kMaxExtent)) {
				ui::Text(std::format("The resolution {}x{} is above the DLSS maximum of {}x{}.", output.width, output.height, kMaxExtent, kMaxExtent),
					{ .tone = ui::Tone::kWarning, .wrap = true });
				ui::Text("DLSS will not work. Lower the resolution or pick another method.", { .tone = ui::Tone::kWarning, .wrap = true });
			}

			const bool externalMethod =
				render::temporal::IsExternalUpscaler(static_cast<render::temporal::SuperResolutionMethod>(_live.Draft().upscaleMethod));
			if (externalMethod) {
				const auto method = static_cast<render::temporal::SuperResolutionMethod>(_live.Draft().upscaleMethod);
				const auto& scales = GetQualityScales(method, output);
				const auto quality = [&](std::uint32_t a_mode, std::string_view a_name) {
					return ui::Option<std::uint32_t>{ a_mode, scales[a_mode] > 0.0f ? std::format("{} ({:.0f}%)", a_name, scales[a_mode] * 100.0f) : std::string(a_name) };
				};
				const std::array qualityModes{
					quality(0, method == render::temporal::SuperResolutionMethod::kDLSS ? "DLAA" : "Native AA"),
					quality(1, "Quality"),
					quality(2, "Balanced"),
					quality(3, "Performance"),
					quality(4, "Ultra Performance")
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
							{ "sharpness_dlss", { .label = "Sharpening", .help = "0 is off." } },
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
						ui::Option<std::uint32_t>{ 0, "NVIDIA default" },
						ui::Option<std::uint32_t>{ 1, "J" },
						ui::Option<std::uint32_t>{ 2, "K" },
						ui::Option<std::uint32_t>{ 3, "L" },
						ui::Option<std::uint32_t>{ 4, "M" }
					};
					field.Choice(&Settings::presetDLSS, presets, { .label = "DLSS preset" });
					if (render::temporal::ray_reconstruction::IsSupported()) {
						static const std::array rrPresets{
							ui::Option<std::uint32_t>{ 0, "NVIDIA default" },
							ui::Option<std::uint32_t>{ 1, "D" },
							ui::Option<std::uint32_t>{ 2, "E" },
							ui::Option<std::uint32_t>{ 3, "F" }
						};
						field.Choice(&Settings::presetDLSSRR, rrPresets,
							{ .label = "Ray Reconstruction preset", .help = "Used when Path Tracing or Global Illumination uses DLSS Ray Reconstruction." });
					}
				}
			}

			const auto effectiveName =
				render::temporal::presentation::Name(status.effective.superResolution);
			const auto selectedName = MethodName(_live.Draft().upscaleMethod);
			const auto selectedAvailability = availability(_live.Draft().upscaleMethod);
			if (status.transitionInFlight) {
				ui::Text(std::format("Switching to {}...", selectedName), { .tone = ui::Tone::kDisabled });
			} else if (selectedAvailability.kind !=
					   render::temporal::presentation::AvailabilityKind::kAvailable) {
				ui::Text(std::format("{} {} remains active.", selectedAvailability.reason, effectiveName), { .wrap = true });
			} else if (status.effective.superResolution !=
						   static_cast<render::temporal::SuperResolutionMethod>(
							   _live.Draft().upscaleMethod) &&
					   !status.failure.empty()) {
				ui::Text(std::format("Could not activate {}. {} remains active; see Debug.", selectedName, effectiveName), { .wrap = true });
			}
		}

		if (const ui::Section section{ "upscaling-latency", { .title = "Latency" } }; section) {
			using render::temporal::LatencyBackend;
			const auto& latency = status.latency;
			const bool reflexActive = status.latencyBackend == LatencyBackend::kReflex;
			const bool dlssgForcesLatency =
				status.effective.frameGenerationEnabled &&
				status.effective.frameGeneration ==
					render::temporal::FrameGenerationMethod::kDLSSG;
			std::string latencyStatus;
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
				latencyStatus = DescribeLatencyFailure(status, _live.Draft().latencyReduction != 0);
				break;
			}
			ui::Text(latencyStatus, { .tone = ui::Tone::kDisabled, .wrap = true });
			const std::array reductions{
				ui::Option<std::uint32_t>{ 0, "Off" },
				ui::Option<std::uint32_t>{ 1, "On" },
				ui::Option<std::uint32_t>{ 2, "On + Boost", reflexActive }
			};
			field.Choice(&Settings::latencyReduction, reductions, { .label = "Latency Reduction" });
			field(&Settings::latencyFpsLimitEnabled, { .label = "Frame Rate Limit" });
			{
				const ui::Disabled unlimited{ !_live.Draft().latencyFpsLimitEnabled };
				field(&Settings::latencyFpsLimit, { .label = "Limit", .help = "Counts real frames, before frame generation.", .format = "%.0f" });
			}
			const ui::Disabled noMarkers{ !latency.markersAvailable };
			field(&Settings::latencyUseMarkers, { .label = "Use Markers To Optimize" });
			if (!latency.markersAvailable)
				ui::Text("Markers need NVIDIA Reflex, which is not running.", { .tone = ui::Tone::kDisabled, .wrap = true });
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
			ui::Option<std::uint32_t>{ 0, "Off" },
			ui::Option<std::uint32_t>{ 1, "Default" },
			ui::Option<std::uint32_t>{ 2, "Verbose" }
		};
		edit.Bind(_live)
			.Choice(&Settings::streamlineLogLevel, logLevels, { .label = "Streamline logging" });
		const auto [scale, ready] = pipeline.Renderer().GetReadiness();
		ui::DrawTextField({ "sr-render", { .label = "Render" } },
			std::format("{}x{} -> {}x{} ({:.0f}%)", renderWidth, renderHeight,
				currentStatus.display.output.width, currentStatus.display.output.height, scale * 100.0f));
		ui::DrawTextField({ "sr-resources", { .label = "Resources" } }, ready ? "ready" : "not ready");
		ui::DrawTextField({ "sr-requested", { .label = "Requested" } }, MethodName(settings.upscaleMethod));
		ui::DrawTextField({ "sr-effective", { .label = "Effective" } }, effectiveName);
		if (currentStatus.pending.required)
			ui::DrawTextField({ "sr-restart-required", { .label = "Restart required" } }, currentStatus.pending.reason, ui::Tone::kWarning);
		if (!currentStatus.failure.empty())
			ui::Text(currentStatus.failure, { .tone = ui::Tone::kDisabled, .wrap = true });
		DrawInstalledDlls("DLSS (Streamline) DLLs", false);
		DrawInstalledDlls("FSR (FidelityFX) DLLs", true);
		DrawDebugSnapshotRefresh(pipeline.Renderer().SuperResolutionSnapshot());
	}

	void Upscaling::DrawDebugSnapshotRefresh(render::DebugSnapshotChannel& a_snapshot)
	{
		if (!a_snapshot.HasSelection())
			return;
		if (ui::DrawButtonField({ "debug-snapshot-refresh", { .label = "Snapshot" } }, "Refresh"))
			a_snapshot.Refresh();
		if (a_snapshot.Pending())
			ui::Text("Refresh pending; the previous snapshot remains visible.", { .tone = ui::Tone::kDisabled, .wrap = true });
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
