#include "PerformanceOverlay.h"

#include "Host/FeatureWindow.h"
#include "Host/HostClient.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/ProfilingRenderer.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "OverlayTable.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameProfiler.h"
#include "Render/NativeShaderFamily.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderSubclassHooks.h"
#include "Render/TemporalPipeline.h"
#include "Telemetry/Telemetry.h"
#include "Utils/PerfUtils.h"
#include "Utils/UI.h"

#include <DearModdingUI/Client.h>
#include <RE/B/BSShaderManager.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.performanceoverlay");

		using performance_overlay::DrawMilliseconds;
		using performance_overlay::SortHeaders;
		using performance_overlay::SortRows;

		float Percentage(float a_part, float a_total)
		{
			return a_total > 0.0f ? a_part / a_total * 100.0f : 0.0f;
		}

		float CostPerCall(float a_ms, float a_calls)
		{
			return a_calls > 0.0f ? a_ms / a_calls : 0.0f;
		}

		// The injection targets a table row covers; empty for summary rows.
		std::vector<engine::ShaderInjectionTarget> RowTargets(const DrawCallRow& a_row)
		{
			using Target = engine::ShaderInjectionTarget;
			if (a_row.shaderType < 0)
				return {};
			const auto type = static_cast<RE::BSShaderManager::ShaderEnum>(a_row.shaderType);
			if (type == RE::BSShaderManager::ShaderEnum::kDFPrepass)
				return { Target::kDeferredPrepass, Target::kBsdfLight };
			const auto target = engine::ResolveGraphicsShaderTarget(type, a_row.label);
			return target ? std::vector{ *target } : std::vector<Target>{};
		}

		const char* ShaderTooltip(int a_type)
		{
			using Type = RE::BSShaderManager::ShaderEnum;
			switch (static_cast<Type>(a_type)) {
			case Type::kSky:
				return "Draw calls for the sky dome, clouds, and related effects.";
			case Type::kWater:
				return "Draw calls for water surfaces and effects.";
			case Type::kLighting:
				return "Draw calls for dynamic and static lighting passes.";
			case Type::kEffect:
				return "Draw calls for special effects, particles, and post-processing.";
			case Type::kUtility:
				return "Draw calls for utility passes, such as shadow masks or G-buffer fills.";
			case Type::kDistantTree:
				return "Draw calls for distant tree rendering (LOD vegetation).";
			case Type::kParticle:
				return "Draw calls for particle systems (smoke, sparks, etc.).";
			case Type::kBloodSpatter:
				return "Draw calls for blood splatter effects.";
			case Type::kImageSpace:
				return "Draw calls for image space post-processing effects.";
			default:
				return "Draw calls for this shader type.";
			}
		}

		dmui::TextTone MetricTone(float a_value, bool a_costPerCall)
		{
			using Settings = performance_overlay::Settings;
			const float good = a_costPerCall ? Settings::kCostPerCallGoodThreshold : Settings::kFrameTimeGoodThreshold;
			const float warning = a_costPerCall ? Settings::kCostPerCallWarningThreshold : Settings::kFrameTimeWarningThreshold;
			return a_value < good ? dmui::TextTone::kSuccess : a_value < warning ? dmui::TextTone::kWarning :
			                                                                       dmui::TextTone::kError;
		}
	}

	PerformanceOverlay* PerformanceOverlay::GetSingleton()
	{
		static PerformanceOverlay instance;
		return &instance;
	}

	void PerformanceOverlay::Load()
	{
		engine::InstallShaderSubclassHooks();
		if (!engine::EnsureDrawProfilingInstalled())
			FailLoad("Cannot install shader draw timing boundary");
		QueryPerformanceFrequency(&_frequency);
		QueryPerformanceCounter(&_lastFrame);
		if (!render::RegisterPreSwap(*this, [this] { QueryPerformanceCounter(&_presentStart); }) ||
			!render::RegisterPostSwap(*this, [this] { AccumulatePresentTime(); }))
			L->warn("Present timing unavailable; frame boundary callbacks were not registered");
		L->info("Loaded: ShowInOverlay={} FrameHistorySize={} toggle_hotkey={}",
			settings.ShowInOverlay, settings.FrameHistorySize, settings.toggleHotkey);
	}

	std::expected<void, std::string> PerformanceOverlay::StartComparison(const performance_overlay::ABComparison::Variant& a_variant, const performance_overlay::ABComparison::RunOptions& a_options)
	{
		const auto state = host::HostClient::Get().Client().QueryState();
		if (!state || state->state != DMUI_HOST_STATE_READY)
			return std::unexpected("the DearModdingUI host is not ready, and the comparison advances only from its frame tick");
		return performance_overlay::ABComparison::Try([&] {
			if (a_variant.Empty())
				_comparison.StartCostRun(a_options);
			else
				_comparison.StartRun(a_variant, a_options, "variant", "current");
		});
	}

	std::expected<void, std::string> PerformanceOverlay::StopComparison()
	{
		return performance_overlay::ABComparison::Try([&] { _comparison.SetInterval(0); });
	}

	void PerformanceOverlay::AccumulatePresentTime()
	{
		LARGE_INTEGER end;
		QueryPerformanceCounter(&end);
		const auto ms = static_cast<float>(static_cast<double>(end.QuadPart - _presentStart.QuadPart) * 1000.0 / static_cast<double>(_frequency.QuadPart));
		_smoothPresentMs = _smoothPresentMs * 0.95f + ms * 0.05f;
	}

	bool PerformanceOverlay::FramesCapped() const
	{
		return _frameGeneration || (_refreshHz > 0.0f && _fps >= _refreshHz * 0.97f);
	}

	void PerformanceOverlay::OnDataLoaded()
	{
		_comparison.CaptureBaseline();
		QueryPerformanceCounter(&_lastFrame);
		_history.Resize(static_cast<std::size_t>(settings.FrameHistorySize));
		_postHistory.Resize(static_cast<std::size_t>(settings.FrameHistorySize));
		DEVMODEW mode{};
		mode.dmSize = sizeof(mode);
		if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode))
			_refreshHz = std::max(30.0f, static_cast<float>(mode.dmDisplayFrequency));
	}

	void PerformanceOverlay::OnRuntimeQuarantined(std::string_view, std::string_view) noexcept
	{
		_comparison.Abort("Performance Overlay was quarantined; restart required");
	}

	void PerformanceOverlay::UpdateGraphValues()
	{
		_history.Resize(static_cast<std::size_t>(settings.FrameHistorySize));
		_postHistory.Resize(static_cast<std::size_t>(settings.FrameHistorySize));
		LARGE_INTEGER counter{};
		QueryPerformanceCounter(&counter);
		_frameMs = Util::CalcFrameTime(counter.QuadPart - _lastFrame.QuadPart, _frequency.QuadPart);
		_lastFrame = counter;
		_fps = Util::CalcFPS(_frameMs);
		AccumulateFrameStats();
		if (_overlayFrequency.QuadPart == 0) {
			QueryPerformanceFrequency(&_overlayFrequency);
			QueryPerformanceCounter(&_lastUpdate);
		}
		QueryPerformanceCounter(&counter);
		const float delta = static_cast<float>(counter.QuadPart - _lastUpdate.QuadPart) /
		                    static_cast<float>(_overlayFrequency.QuadPart);
		_lastUpdate = counter;

		// The open hitch would dominate the graph scale.
		if (!_graphGate.ShouldSample(++_hostTick))
			return;

		_history.Push(_frameMs);
		const auto samples = _history.GetData();
		_averageMs = std::accumulate(samples.begin(), samples.end(), 0.0f) / static_cast<float>(samples.size());
		float variance{};
		for (float sample : samples) {
			const float diff = sample - _averageMs;
			variance += diff * diff;
		}
		const float deviation = std::sqrt(variance / static_cast<float>(samples.size()));
		const float spread = std::clamp(deviation * Settings::kGraphSpreadMultiplier,
			Settings::kGraphMinSpread, Settings::kGraphMaxSpread);
		_graphMax += Settings::kSmoothingFactor * (_averageMs + spread - _graphMax);
		if (_frameGeneration) {
			_postHistory.Push(_frameMs / _postMultiplier);
		}
		if (_smoothFrameWeight > 0.0 && _smoothTimeSumMs > 0.0) {
			_displayMs = static_cast<float>(_smoothTimeSumMs / _smoothFrameWeight);
			_displayFps = Util::CalcFPS(_displayMs);
		} else {
			_displayMs = _frameMs;
			_displayFps = _fps;
		}
		// Avg and 1% low sort the whole window, so they refresh on an interval.
		_updateTimer += delta;
		if (_updateTimer >= std::max(settings.UpdateInterval, Settings::kMinStatsRefreshSeconds)) {
			UpdateFrameStats();
			_updateTimer = 0.0f;
		}
	}

	void PerformanceOverlay::AccumulateFrameGeneration(double a_decay)
	{
		const auto diagnostics = render::TemporalPipeline::Get().GetFrameGenerationDiagnostics(false);
		const bool baseline = std::exchange(_postBaseline, true);
		const auto presented = diagnostics.providerPresentedFrames - _presentedFrames;
		const auto dispatches = diagnostics.dispatches - _dispatches;
		_presentedFrames = diagnostics.providerPresentedFrames;
		_dispatches = diagnostics.dispatches;
		const bool wasGenerating = std::exchange(_frameGeneration, diagnostics.active);
		// A new session or a reopened overlay starts an empty post-FG graph.
		if (_frameGeneration && (!wasGenerating || !baseline))
			_postHistory.Clear();
		_postMeasured = _frameGeneration && diagnostics.providerPresentedFrameCountAvailable;
		// A provider that reports no count generates one frame per real frame.
		if (!_postMeasured)
			_postMultiplier = Settings::kFrameGenerationMultiplier;
		// Presents outside measured generation still count, so the ratio restarts.
		if (!_postMeasured || !baseline) {
			_smoothPresented = _smoothDispatches = 0.0;
			return;
		}
		_smoothPresented = _smoothPresented * a_decay + static_cast<double>(presented);
		_smoothDispatches = _smoothDispatches * a_decay + static_cast<double>(dispatches);
		if (_smoothDispatches > 0.0)
			_postMultiplier = std::max(1.0f, static_cast<float>(_smoothPresented / _smoothDispatches));
	}

	void PerformanceOverlay::ResetFrameStats()
	{
		_postBaseline = false;
		_smoothTimeSumMs = 0.0;
		_smoothFrameWeight = 0.0;
		_windowFrameMs.clear();
		_windowSumMs = 0.0;
		_windowAvgMs = _windowP99Ms = _windowFastestMs = _windowSlowestMs = 0.0f;
	}

	void PerformanceOverlay::AccumulateFrameStats()
	{
		if (_frameMs <= 0.0f)
			return;
		// Decay by elapsed time, not frame count; the sums' ratio stays frames / time.
		const double timeConstantMs = std::max(settings.UpdateInterval, Settings::kMinSmoothingSeconds) * 1000.0;
		const double decay = std::exp(-_frameMs / timeConstantMs);
		_smoothTimeSumMs = _smoothTimeSumMs * decay + _frameMs;
		_smoothFrameWeight = _smoothFrameWeight * decay + 1.0;
		AccumulateFrameGeneration(decay);

		// Hitches stay in so the average matches frames / elapsed time.
		_windowFrameMs.push_back(_frameMs);
		_windowSumMs += _frameMs;
		constexpr double windowMs = Settings::kStatsWindowSeconds * 1000.0;
		while (_windowFrameMs.size() > 1 && _windowSumMs - _windowFrameMs.front() >= windowMs) {
			_windowSumMs -= _windowFrameMs.front();
			_windowFrameMs.pop_front();
		}
	}

	void PerformanceOverlay::UpdateFrameStats()
	{
		if (_windowFrameMs.empty() || _windowSumMs < Settings::kStatsMinSeconds * 1000.0) {
			_windowAvgMs = _windowP99Ms = _windowFastestMs = _windowSlowestMs = 0.0f;
			return;
		}
		_windowAvgMs = static_cast<float>(_windowSumMs / static_cast<double>(_windowFrameMs.size()));
		// 1% low is the FPS of the 99th percentile frame time.
		std::vector<float> sorted(_windowFrameMs.begin(), _windowFrameMs.end());
		const auto index = static_cast<std::size_t>(0.99 * static_cast<double>(sorted.size() - 1));
		std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(index), sorted.end());
		_windowP99Ms = sorted[index];
		const auto [fastest, slowest] = std::ranges::minmax(_windowFrameMs);
		_windowFastestMs = fastest;
		_windowSlowestMs = slowest;
	}

	void PerformanceOverlay::TickHostFrame(std::uint64_t a_used, std::uint64_t a_budget)
	{
		_vramUsed = a_used;
		_vramBudget = a_budget;
		// A cost run needs frame time only, so draw profiling stays off for it.
		const bool drawTimings = settings.ShowInOverlay || _comparison.WantsDrawTimings();
		const bool consuming = drawTimings || _comparison.Testing() || telemetry::pump::Enabled();
		if (drawTimings) {
			render::profiling::KeepActive();
			render::profiling::KeepShaderTimings();
		}
		if (!consuming) {
			QueryPerformanceCounter(&_lastFrame);
			_overlayFrequency = {};
			_graphGate = {};
			ResetFrameStats();
			return;
		}
		// FO4: DearModdingUI supplies the native-frame UI cadence independently of the deferred scene.
		UpdateGraphValues();
		if (!_comparison.Testing())
			return;
		render::PostToFrame([this, rows = BuildRows(_frameMs), now = Util::GetNowSecs(), capped = FramesCapped()] {
			try {
				if (_comparison.Testing())
					_comparison.Update(now, rows, capped);
			} catch (const std::exception& error) {
				_comparison.Abort(error.what());
			}
		});
	}

	std::vector<DrawCallRow> PerformanceOverlay::BuildRows(float a_totalMs) const
	{
		std::vector<DrawCallRow> rows;
		float measured{}, calls{};
		const auto timings = render::profiling::GetShaderTimings();
		for (const auto& timing : timings) {
			measured += timing.milliseconds;
			calls += timing.calls;
		}
		for (const auto& timing : timings) {
			rows.push_back({ timing.name, timing.type, static_cast<int>(timing.calls),
				timing.milliseconds, Percentage(timing.milliseconds, measured),
				CostPerCall(timing.milliseconds, timing.calls),
				ShaderTooltip(timing.type),
				true, {}, {} });
		}
		float other = a_totalMs - measured;
		if (std::abs(other) < 1e-4f)
			other = 0.0f;
		const float timedPasses = render::profiling::GetProfiler().GetTotalTimeMs();
		// Capped at the unattributed time it is carved from.
		const float present = std::min(_smoothPresentMs, std::max(0.0f, other));
		const float remainingOther = std::max(0.0f, other - present);
		rows.push_back({ "Timed passes:", -3, -1, timedPasses, Percentage(timedPasses, a_totalMs), 0.0f,
			"GPU time of every profiled pass, including engine passes such as the deferred composite and landscape prepass.", true, {}, {} });
		rows.push_back({ "Present:", -4, -1, present, Percentage(present, a_totalMs), 0.0f,
			"CPU time spent waiting inside Main::Swap, which presents the frame. Capped at the frame time not attributed to shader types, so it can read lower than the measured wait.", true, {}, {} });
		rows.push_back({ "Other:", -2, -1, remainingOther, Percentage(remainingOther, a_totalMs), 0.0f,
			"Frame time not attributed to any measured shader type or to Present. This includes UI, post-processing, engine work, and timed passes (whose GPU time is shown separately).", true, {}, {} });
		rows.push_back({ "Total:", -1, static_cast<int>(calls), a_totalMs, 100.0f,
			CostPerCall(a_totalMs, calls), "Total frame time.", true, {}, {} });
		return rows;
	}

	performance_overlay::OverlayMetrics PerformanceOverlay::CollectMetrics() const
	{
		float calls{};
		if (settings.ShowDrawCalls) {
			for (const auto& timing : render::profiling::GetShaderTimings())
				calls += timing.calls;
		}
		return {
			.fps = _displayFps,
			.frameMs = _displayMs,
			.averageMs = _windowAvgMs,
			.p99Ms = _windowP99Ms,
			.fastestMs = _windowFastestMs,
			.slowestMs = _windowSlowestMs,
			.graphMaxMs = _graphMax,
			.frameGeneration = _frameGeneration,
			.postMeasured = _postMeasured,
			.postMultiplier = _frameGeneration ? _postMultiplier : 1.0f,
			.vramUsed = _vramUsed,
			.vramBudget = _vramBudget,
			.drawCalls = calls,
			.history = _history,
			.postHistory = _postHistory
		};
	}

	void PerformanceOverlay::DrawDrawCalls(const std::vector<DrawCallRow>& a_rows)
	{
		auto rows = a_rows;
		if (!dmui::ui::BeginTable("ShaderTimings", 4,
				dmui::ui::TableFlags::kSortable | dmui::ui::TableFlags::kRowBg | dmui::ui::TableFlags::kBordersOuterH |
					dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kPadOuterX))
			return;
		const char* labels[]{ "Shader Type", "Draw Calls", "Frame Time", "Cost/Call" };
		const auto sort = SortHeaders(labels, 2);
		SortRows(rows, sort, [&sort](const auto& a_row) {
			switch (sort.column) {
			case 1:
				return static_cast<float>(a_row.drawCalls);
			case 3:
				return a_row.costPerCall;
			default:
				return a_row.frameTime;
			}
		});
		const auto ownership = engine::GetShaderOwnershipConfig();
		for (const auto& row : rows) {
			dmui::ui::TableNextRow();
			(void)dmui::ui::TableSetColumnIndex(0);
			if (const auto targets = RowTargets(row); targets.empty()) {
				dmui::ui::TextUnformatted(row.label.c_str());
				ui::Tooltip(row.tooltip.c_str());
			} else {
				const bool on = ownership.targets[targets.front()];
				if (dmui::ui::Selectable(std::format("{}{}###{}", row.label, on ? "" : " (off)", row.label).c_str()) && !settings::liveComparisonActive)
					Menu::ToggleShaderTargets(row.label, targets);
				ui::Tooltip("%s\nClick to switch its custom shaders until the game closes.", row.tooltip.c_str());
			}
			(void)dmui::ui::TableSetColumnIndex(1);
			if (row.drawCalls >= 0)
				dmui::ui::Text("%d", row.drawCalls);
			else
				dmui::ui::TextUnformatted("-");
			(void)dmui::ui::TableSetColumnIndex(2);
			DrawMilliseconds(row.frameTime, MetricTone(row.frameTime, false), true);
			(void)dmui::ui::TableSetColumnIndex(3);
			if (row.drawCalls >= 0)
				DrawMilliseconds(row.costPerCall, MetricTone(row.costPerCall, true), true);
			else
				dmui::ui::TextUnformatted("-");
		}
		dmui::ui::EndTable();
	}

	void PerformanceOverlay::DrawWindow()
	{
		if (!settings.ShowInOverlay)
			return;
		using performance_overlay::OverlayStyle;
		performance_overlay::OverlayCanvas canvas{ settings, _overlaySize };
		const auto metrics = CollectMetrics();
		const auto passGraph = [&] {
			canvas.Widgets([&] { ProfilingRenderer::RenderStatistics(ProfilingRenderer::Surface::kOverlay, settings.HiddenProfilerGroups); });
		};
		if (settings.Style == OverlayStyle::kClassic) {
			// A fixed width that every section fills, so numbers never resize it.
			const bool tables = settings.ShowDrawCalls || settings.ShowCSPasses;
			const float width = tables ? Settings::kClassicTableWidth : Settings::kClassicWidth;
			canvas.Widen((_comparisonShown ? Settings::kComparisonWidth : width) * canvas.Scale());
			if (settings.ShowFPS)
				performance_overlay::DrawClassicRates(canvas, metrics, settings);
			if (settings.ShowDrawCalls) {
				performance_overlay::DrawClassicHeading(canvas, "Draw Calls");
				canvas.Widgets([&] { DrawDrawCalls(BuildRows(_displayMs)); });
			}
			if (settings.ShowCSPasses) {
				performance_overlay::DrawClassicHeading(canvas, "Render Passes", performance_overlay::Milliseconds(render::profiling::GetProfiler().GetTotalTimeMs()));
				passGraph();
			}
			if (settings.ShowVRAM)
				performance_overlay::DrawClassicVRAM(canvas, metrics);
		} else {
			performance_overlay::DrawStyle(canvas, metrics, settings);
			if (settings.Style == OverlayStyle::kAnalysis && settings.ShowCSPasses)
				passGraph();
		}
		_comparisonShown = canvas.Widgets([&] { _comparison.DrawResults(); });
		if (_comparisonShown)
			canvas.Widen(Settings::kComparisonWidth * canvas.Scale());
		_overlaySize = canvas.Finish();
	}

	void PerformanceOverlay::DrawGroupFilter(cs::settings::SettingsEdit& a_edit, Settings& a_draft)
	{
		auto& hidden = a_draft.HiddenProfilerGroups;
		const ui::Section section{ "overlay-pass-groups", "Overlay Pass Groups", ui::Collapsible{ .count = hidden.size() } };
		if (!section)
			return;
		auto groups = ProfilingRenderer::CurrentGroups();
		groups.insert(groups.end(), hidden.begin(), hidden.end());
		std::ranges::sort(groups);
		groups.erase(std::ranges::unique(groups).begin(), groups.end());

		const auto button = [&](const char* a_id, const char* a_label, const char* a_help, auto a_apply) {
			const auto result = ui::DrawActionField({ a_id, { .label = a_label, .help = a_help } }, [&](const char* a_suffix) {
				const bool pressed = dmui::ui::Button(std::format("{}{}", a_label, a_suffix).c_str());
				return ui::EditResult{ pressed, pressed };
			});
			if (a_edit.Apply(result))
				a_apply();
		};
		button("overlay-groups-show-all", "Show all", "Draws every profiler group in the overlay.", [&] { hidden.clear(); });
		button("overlay-groups-hide-all", "Hide all", "Hides every group listed here from the overlay.", [&] { hidden = groups; });

		if (groups.empty())
			dmui::ui::TextDisabled("No profiler groups yet (enter game world)");
		for (const auto& group : groups) {
			const auto listed = std::ranges::find(hidden, group);
			bool shown = listed == hidden.end();
			const auto result = ui::DrawActionField({ "overlay-group-" + group, { .label = group } }, [&](const char* a_suffix) {
				const bool changed = dmui::ui::Checkbox(std::format("Show{}", a_suffix).c_str(), &shown);
				return ui::EditResult{ changed, changed };
			});
			if (!a_edit.Apply(result))
				continue;
			if (shown)
				hidden.erase(listed);
			else
				hidden.push_back(group);
			a_draft.NormalizeHiddenGroups();
		}
	}

	void PerformanceOverlay::DrawSettings()
	{
		cs::settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		constexpr auto clamped = dmui::ui::SliderFlags::kAlwaysClamp;
		if (const ui::Section section{ "overlay-content", "Display Options" }; section) {
			field(&Settings::ShowInOverlay);
			if (_live.Draft().ShowInOverlay) {
				field(&Settings::ShowFPS);
				field(&Settings::ShowDrawCalls);
				field(&Settings::ShowVRAM);
				field(&Settings::ShowCSPasses);
				if (_live.Draft().ShowFPS) {
					field(&Settings::ShowPreFGFrameTimeGraph, { .label = _frameGeneration ? "Show Pre-FG Frametime Graph" : "Show Frametime Graph" });
					if (_frameGeneration)
						field(&Settings::ShowPostFGFrameTimeGraph);
				}
			}
		}
		if (_live.Draft().ShowInOverlay && _live.Draft().ShowCSPasses)
			DrawGroupFilter(edit, field.Values());
		if (_live.Draft().ShowInOverlay) {
			if (const ui::Section section{ "overlay-style", "Style" }; section) {
				using performance_overlay::OverlayStyle;
				field.Choice(&Settings::Style, { .help = performance_overlay::StyleHint(_live.Draft().Style) });
				if (_live.Draft().Style != OverlayStyle::kClassic) {
					field(&Settings::TargetFPS, { .format = "%.0f", .flags = clamped });
					field(&Settings::ColorCodeValues);
					field(&Settings::HighlightStutters);
				}
			}
			if (const ui::Section section{ "overlay-layout", "Appearance" }; section) {
				field(&Settings::TextSize, { .format = "%.2f", .flags = clamped });
				field(&Settings::BackgroundOpacity, { .format = "%.2f", .flags = clamped });
				field(&Settings::ShowBorder);
				field(&Settings::UpdateInterval, { .help = "How long the FPS readout averages over. It updates every frame; higher values steady it, lower values follow changes faster. Avg and 1% low refresh at this rate too (at most 4 times a second).", .format = "%.2f seconds", .flags = clamped });
				field(&Settings::FrameHistorySize, { .format = "%d", .flags = clamped });
				if (dmui::ui::Button("Reset Layout"))
					host::HostClient::Get().ResetWindow(*this);
			}
		}
		if (const ui::Section section{ "overlay-ab-test", "A/B Testing" }; section) {
			_comparison.DrawControls();
			_comparison.DrawCostControls();
			_comparison.DrawResults();
		}
	}

	const host::FeatureWindow* PerformanceOverlay::GetWindow()
	{
		static const host::FeatureWindow window{
			.name = "Performance Overlay",
			.pageId = "overlay",
			.title = "Community Shaders Overlay",
			.hotkey = { "dearmodding.cs.performance-overlay.toggle", "Toggle Performance Overlay", settings.toggleHotkey },
			.toggle = [this] { host::HostClient::PostSwitch(*this, "ShowInOverlay", !settings.ShowInOverlay); },
			.shown = [this] { return settings.ShowInOverlay; },
			.options = [this] { return WindowOptions(); },
			.draw = [this] { DrawWindow(); }
		};
		return &window;
	}

	DMUI_ManagedOverlayOptions PerformanceOverlay::WindowOptions() const noexcept
	{
		return {
			.anchor = DMUI_OVERLAY_ANCHOR_FREE,
			.offset = { 10.0f, 10.0f },
			.size = _overlaySize,
			.minimumSize = { 0.0f, 0.0f },
			.maximumSize = { 0.0f, 0.0f },
			.opacity = settings.BackgroundOpacity,
			.contentScale = settings.TextSize,
			// The canvas draws both in the style's own colors.
			.backgroundVisible = 0u,
			.borderVisible = 0u,
			.allowArrangement = 1u
		};
	}

	void PerformanceOverlay::RestoreDefaultSettings()
	{
		_comparison.SetInterval(0);
		_history.Resize(600);
		_postHistory.Resize(600);
		_displayMs = _displayFps = 0.0f;
		ResetFrameStats();
		_graphMax = 50.0f;
	}

	void PerformanceOverlay::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink.Field("enabled", settings.ShowInOverlay)
			.Field("fps", static_cast<double>(_displayFps))
			.Field("frame_ms", static_cast<double>(_frameMs))
			.Field("avg_ms", static_cast<double>(_windowAvgMs))
			.Field("refresh_hz", static_cast<double>(_refreshHz))
			.Field("frame_history_size", static_cast<std::int64_t>(settings.FrameHistorySize))
			.Field("engine_frame_sequence", static_cast<std::int64_t>(render::profiling::FrameSequence()))
			.Field("ab_testing", _comparison.Testing())
			.Field("ab_restore_pending", _comparison.RestorePending())
			.Field("ab_scripted_running", _comparison.ScriptedRunning())
			.Field("post_fg_shown", _frameGeneration)
			.Field("post_fg_measured", _postMeasured)
			.Field("post_fg_multiplier", static_cast<double>(_postMultiplier))
			.Field("vram_available", _vramBudget > 0)
			.Field("vram_used_mb", static_cast<std::int64_t>(_vramUsed / (1024 * 1024)))
			.Field("vram_budget_mb", static_cast<std::int64_t>(_vramBudget / (1024 * 1024)));
	}

	namespace
	{
		cs::AutoRegister<PerformanceOverlay> _autoRegister;
	}
}
