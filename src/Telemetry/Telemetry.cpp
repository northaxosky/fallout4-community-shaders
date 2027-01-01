#include "Telemetry/Telemetry.h"

#include "BuildIdentity.h"
#include "Feature.h"
#include "FeatureState.h"
#include "Log.h"
#include "LogThrottle.h"
#include "Plugin.h"
#include "Render/Engine.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameProfiler.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjection.h"
#include "Render/SkyReflectionCube.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/CSUtil.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <sstream>

namespace cs::telemetry
{
	namespace
	{
		std::atomic<std::uint64_t> g_frame{ 0 };
		std::atomic_bool g_enabled{ settings::core::Logging{}.telemetry };
		std::atomic<std::uint32_t> g_intervalSeconds{ settings::core::Logging{}.telemetryIntervalSeconds };
		std::atomic<std::uint64_t> g_lastEmitMilliseconds{ 0 };
		std::atomic_bool g_dumpRequested{ false };
		bool g_installed = false;
		// without the post-composite anchor the pump never ticks
		std::atomic_bool g_compositeSamplingAvailable{ true };

		void CollectShaderInjection(Sink& a_sink)
		{
			cs::render::profiling::CollectPassTimings(a_sink);
			const auto summary =
				cs::engine::GetShaderInjectionSummary();
			a_sink
				.Field(
					"published",
					static_cast<std::int64_t>(
						summary.published))
				.Field("stock_matches", summary.matches)
				.Field(
					"replacements",
					summary.substitutions)
				.Field(
					"passthrough_compile_failed",
					summary.passthroughCompileFail)
				.Field(
					"passthrough_not_ready",
					summary.passthroughNotReady)
				.Field("dispatches", summary.dispatches)
				.Field("draw_frame", static_cast<std::int64_t>(summary.draw.frame))
				.Field("draw_scopes", summary.draw.scopes)
				.Field("draw_captures", summary.draw.captures)
				.Field("draw_restores", summary.draw.restores)
				.Field("draw_d3d_binds", summary.draw.d3dBinds)
				.Field("draw_bind_resolves", summary.draw.bindResolves)
				.Field("draw_bind_resolve_misses", summary.draw.bindResolveMisses)
				.Field("frame_binding_skipped", summary.draw.frameBindings.skipped)
				.Field(
					"compute_bridge_installed",
					summary.computeBridge.installed)
				.Field(
					"compute_bridge_calls",
					summary.computeBridge.bridgeCalls)
				.Field(
					"compute_bridge_matches",
					summary.computeBridge.matchingDispatches)
				.Field(
					"compute_bridge_context_mismatch",
					summary.computeBridge.contextRejections)
				.Field(
					"compute_bridge_phase_rejected",
					summary.computeBridge.phaseRejections)
				.Field(
					"compute_bridge_shader_rejected",
					summary.computeBridge.shaderRejections);

			for (std::uint8_t index = 0;
				index <
				static_cast<std::uint8_t>(
					cs::engine::ShaderInjectionTarget::kCount);
				++index) {
				const auto target =
					cs::engine::GetShaderInjectionTargetSnapshot(
						static_cast<cs::engine::ShaderInjectionTarget>(
							index));
				if (!target.published || target.name.empty()) {
					continue;
				}
				a_sink
					.Field(
						target.name + "_stock_matches",
						target.matches)
					.Field(
						target.name + "_replacements",
						target.substitutions)
					.Field(
						target.name + "_dispatches",
						target.dispatches)
					.Field(target.name + "_draws", target.draws);
				if ((cs::engine::ShaderInjectionTargetStages(target.id) &
						cs::engine::ShaderStageBit(cs::engine::ShaderStage::kCompute)) != 0) {
					a_sink
						.Field(target.name + "_enabled", target.enabled)
						.Field(target.name + "_observed_compute_shaders", target.observedComputeShaders)
						.Field(target.name + "_compute_bind_calls", target.computeBindCalls);
				}
			}
		}

		[[nodiscard]] toml::array TomlVector3(
			float a_x,
			float a_y,
			float a_z)
		{
			return toml::array{
				static_cast<double>(a_x),
				static_cast<double>(a_y),
				static_cast<double>(a_z)
			};
		}

		void CollectDumpContext(toml::table& a_root)
		{
			// DumpAll runs from the post-composite render hook.
			auto* player = RE::PlayerCharacter::GetSingleton();
			const auto position = player ? player->GetPosition() : RE::NiPoint3{};
			const bool positionAvailable = player && std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
			a_root.insert_or_assign(
				"player_position_available",
				positionAvailable);
			if (positionAvailable) {
				a_root.insert_or_assign(
					"player_position",
					TomlVector3(position.x, position.y, position.z));
			}

			const auto camera = cs::engine::GetCapturedWorldCameraRecord();
			a_root.insert_or_assign("camera_snapshot_valid", camera.has_value());
			a_root.insert_or_assign(
				"camera_orientation_source",
				"world_jitter_camera_record");
			if (!camera)
				return;

			const auto origin = cs::engine::CameraWorldOrigin(*camera);
			a_root.insert_or_assign(
				"camera_origin",
				TomlVector3(origin.x, origin.y, origin.z));
			a_root.insert_or_assign(
				"camera_view_to_world_row0",
				TomlVector3(
					camera->ViewToWorld[0].x,
					camera->ViewToWorld[0].y,
					camera->ViewToWorld[0].z));
			a_root.insert_or_assign(
				"camera_view_to_world_row1",
				TomlVector3(
					camera->ViewToWorld[1].x,
					camera->ViewToWorld[1].y,
					camera->ViewToWorld[1].z));
			a_root.insert_or_assign(
				"camera_view_to_world_row2",
				TomlVector3(
					camera->ViewToWorld[2].x,
					camera->ViewToWorld[2].y,
					camera->ViewToWorld[2].z));
		}

		void CollectFrameBuffer(Sink& a_sink)
		{
			const auto camera = cs::engine::GetCapturedWorldCameraRecord();
			a_sink.Field("camera_record_valid", camera.has_value());
			if (!camera) {
				return;
			}
			a_sink
				.Field(
					"record_pos_adjust",
					TomlVector3(
						camera->PosAdjust.x,
						camera->PosAdjust.y,
						camera->PosAdjust.z))
				.Field(
					"record_prev_pos_adjust",
					TomlVector3(
						camera->PreviousPosAdjust.x,
						camera->PreviousPosAdjust.y,
						camera->PreviousPosAdjust.z));
		}

		void CollectSkyReflectionCube(Sink& a_sink)
		{
			const auto status = cs::engine::GetSkyReflectionCubeStatus();
			a_sink
				.Field("hook_installed", status.hookInstalled)
				.Field("disabled", status.disabled)
				.Field("valid", status.valid)
				.Field("face_mask", static_cast<std::int64_t>(status.faceMask))
				.Field("consumers", static_cast<std::int64_t>(status.consumers))
				.Field("renders", status.renders)
				.Field("faces", status.faces)
				.Field("lod_faces", status.lodFaces)
				.Field("invalidations", status.invalidations)
				.Field("unbound_targets", status.unboundTargets)
				.Field("skipped_no_demand", status.skippedNoDemand)
				.Field("skipped_interior", status.skippedInterior)
				.Field("skipped_sky_hidden", status.skippedSkyHidden)
				.Field("skipped_no_camera", status.skippedNoCamera)
				.Field("skipped_no_targets", status.skippedNoTargets)
				.Field("skipped_no_world", status.skippedNoWorld);
		}
	}

	std::uint64_t CurrentFrame() noexcept
	{
		return g_frame.load(std::memory_order_relaxed);
	}

	namespace pump
	{
		// Framework-owned so enabled reads the same on every feature.
		static void CollectFeature(const Feature& a_feature, Sink& a_sink)
		{
			if (a_feature.SupportsEnableToggle())
				a_sink.Field("enabled", a_feature.IsSwitchedOn());
			if (a_feature.LightingInput())
				a_sink.Field("effective_switch", a_feature.IsLoaded() && a_feature.IsHealthy() && a_feature.IsEnabled())
					.Field("preset_only", a_feature.IsPresetOnly());
			if (a_feature.FollowsShaderOwnership())
				a_sink.Field("suspended", a_feature.IsSuspended());
			if (a_feature.ProducesTelemetry())
				a_feature.CollectTelemetry(a_sink);
		}

		static void DumpAll();

		inline constexpr std::string_view kFrameBufferComponent = "frame_buffer";
		inline constexpr std::string_view kShaderInjectionComponent = "shader_injection";
		inline constexpr std::string_view kSkyReflectionCubeComponent = "sky_reflection_cube";
		inline constexpr std::string_view kPrepassExtraTargetsComponent = "prepass_extra_targets";

		void EmitComponent(
			spdlog::logger* a_logger,
			std::uint64_t a_frame,
			std::string_view a_component,
			void (*a_collect)(Sink&))
		{
			try {
				Sink sink;
				a_collect(sink);
				a_logger->info("frame={} component={} {}", a_frame, a_component, sink.ToLine());
			} catch (...) {
				CS_LOG_ONCE_BY_KEY(
					a_logger,
					spdlog::level::warn,
					a_component,
					"Telemetry collection failed for {}: {}",
					a_component,
					cs::util::CurrentExceptionMessage());
			}
		}

		void Tick()
		{
			const auto frame = g_frame.fetch_add(1, std::memory_order_relaxed) + 1;
			if (g_dumpRequested.exchange(false, std::memory_order_acq_rel)) {
				DumpAll();
			}
			if (!g_enabled.load(std::memory_order_relaxed))
				return;

			const auto now = static_cast<std::uint64_t>(
				std::chrono::duration_cast<std::chrono::milliseconds>(
					std::chrono::steady_clock::now().time_since_epoch())
					.count());
			auto lastEmit = g_lastEmitMilliseconds.load(std::memory_order_relaxed);
			if (lastEmit == 0) {
				g_lastEmitMilliseconds.compare_exchange_strong(
					lastEmit, now, std::memory_order_relaxed);
				return;
			}
			const auto intervalMilliseconds =
				static_cast<std::uint64_t>(
					g_intervalSeconds.load(std::memory_order_relaxed)) *
				1000;
			if (now - lastEmit < intervalMilliseconds || !g_lastEmitMilliseconds.compare_exchange_strong(
															 lastEmit, now, std::memory_order_relaxed)) {
				return;
			}

			auto* logger = cs::log::Get("cs.telemetry");
			EmitComponent(logger, frame, kFrameBufferComponent, CollectFrameBuffer);
			EmitComponent(logger, frame, kShaderInjectionComponent, CollectShaderInjection);
			EmitComponent(logger, frame, kSkyReflectionCubeComponent, CollectSkyReflectionCube);
			EmitComponent(logger, frame, kPrepassExtraTargetsComponent, cs::engine::WritePrepassExtraTargetTelemetry);
			for (const auto* feature : FeatureManager::Get().GetAll()) {
				try {
					if (!feature->ProducesTelemetry() && !feature->SupportsEnableToggle())
						continue;

					Sink sink;
					CollectFeature(*feature, sink);
					const auto fields = sink.ToLine();
					if (fields.empty())
						logger->info("frame={} feature={}", frame, feature->GetName());
					else
						logger->info("frame={} feature={} {}", frame, feature->GetName(), fields);
				} catch (...) {
					CS_LOG_ONCE_BY_KEY(
						logger,
						spdlog::level::warn,
						feature,
						"Telemetry collection failed for {}: {}",
						feature->GetName(),
						cs::util::CurrentExceptionMessage());
				}
			}
		}

		static void DumpAll()
		{
			auto* logger = cs::log::Get("cs.telemetry");
			try {
				toml::table root;
				root.insert_or_assign("build", CS_BUILD_DESCRIBE);
				CollectDumpContext(root);
				root.insert_or_assign("frame", SaturateToInt64(CurrentFrame()));
				root.insert_or_assign("logging", cs::log::ConfigAsToml());

				Sink shaderInjection;
				CollectShaderInjection(shaderInjection);
				root.insert_or_assign(
					kShaderInjectionComponent,
					shaderInjection.AsTable());

				Sink frameBuffer;
				CollectFrameBuffer(frameBuffer);
				root.insert_or_assign(kFrameBufferComponent, frameBuffer.AsTable());

				Sink skyReflectionCube;
				CollectSkyReflectionCube(skyReflectionCube);
				root.insert_or_assign(kSkyReflectionCubeComponent, skyReflectionCube.AsTable());

				Sink prepassExtraTargets;
				cs::engine::WritePrepassExtraTargetTelemetry(prepassExtraTargets);
				root.insert_or_assign(kPrepassExtraTargetsComponent, prepassExtraTargets.AsTable());

				toml::table features;
				for (const auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
					toml::table featureTable;
					try {
						const auto& state = feature->GetState();
						featureTable.insert_or_assign("loaded", feature->IsLoaded());
						featureTable.insert_or_assign("active", feature->IsActive());
						featureTable.insert_or_assign("installed", feature->IsInstalled());
						featureTable.insert_or_assign("desired_active", state.desiredActive);
						featureTable.insert_or_assign(
							"state", std::string(FeatureRuntimeStateName(state.runtimeState)));
						if (!state.detail.empty())
							featureTable.insert_or_assign("detail", state.detail);

						Sink sink;
						CollectFeature(*feature, sink);
						featureTable.insert_or_assign("telemetry", sink.AsTable());
					} catch (...) {
						featureTable.insert_or_assign("telemetry_error", cs::util::CurrentExceptionMessage());
					}
					features.insert_or_assign(feature->GetName(), std::move(featureTable));
				}
				root.insert_or_assign("features", std::move(features));

				std::ostringstream out;
				out << toml::json_formatter{ root };
				logger->info("telemetry-dump {}", out.str());
			} catch (...) {
				logger->warn("Telemetry dump failed: {}", cs::util::CurrentExceptionMessage());
			}
		}

		void RequestDump() noexcept
		{
			g_dumpRequested.store(true, std::memory_order_release);
		}

		void SetEnabled(bool a_enabled)
		{
			const bool enabled =
				a_enabled && g_compositeSamplingAvailable.load(std::memory_order_relaxed);
			if (g_enabled.exchange(enabled, std::memory_order_relaxed) != enabled)
				g_lastEmitMilliseconds.store(0, std::memory_order_relaxed);
		}

		void SetIntervalSeconds(std::uint32_t a_interval)
		{
			g_intervalSeconds.store(a_interval == 0 ? 1 : a_interval, std::memory_order_relaxed);
		}

		bool Enabled() noexcept
		{
			return g_enabled.load(std::memory_order_relaxed);
		}

		std::uint32_t IntervalSeconds() noexcept
		{
			return g_intervalSeconds.load(std::memory_order_relaxed);
		}
	}

	void Install()
	{
		if (g_installed)
			return;
		g_installed = true;
		if (!cs::engine::RegisterPostDeferredComposite([] {
				if (pump::Enabled())
					cs::render::profiling::KeepActive();
				cs::render::profiling::MarkEngineFrame();
				pump::Tick();
			})) {
			g_compositeSamplingAvailable.store(false, std::memory_order_relaxed);
			pump::SetEnabled(false);
			cs::log::Get("cs.telemetry")->error("Telemetry composite sampling disabled: post-composite hook registration failed.");
		}
	}
}
