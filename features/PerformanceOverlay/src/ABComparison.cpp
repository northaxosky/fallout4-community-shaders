#include "ABComparison.h"

#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "OverlayTable.h"
#include "Render/FrameDispatcher.h"
#include "Render/ShaderInjection.h"
#include "Settings/LiveSettings.h"
#include "Utils/PerfUtils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <numeric>
#include <span>
#include <sstream>
#include <stdexcept>

namespace cs::features::performance_overlay
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.performanceoverlay");

		// A switch recreates resources; sample only after both gates pass.
		constexpr int kSettleFrames = 10;

		// Mean Total frame time of one window; none when it sampled nothing.
		std::optional<double> WindowMean(const ABInterval& a_interval)
		{
			double sum = 0.0;
			int count = 0;
			for (const auto& frame : a_interval.frameRows) {
				if (const auto total = std::ranges::find(frame, -1, &DrawCallRow::shaderType); total != frame.end()) {
					sum += total->frameTime;
					++count;
				}
			}
			return count ? std::optional{ sum / count } : std::nullopt;
		}

		// ABBA from B: drift cancels within each pair of windows.
		constexpr bool WindowIsB(int a_window) noexcept
		{
			return a_window % 4 == 0 || a_window % 4 == 3;
		}

		double Median(std::vector<double> a_values)
		{
			const auto middle = a_values.begin() + static_cast<std::ptrdiff_t>(a_values.size() / 2);
			std::ranges::nth_element(a_values, middle);
			if (a_values.size() % 2)
				return *middle;
			return (*middle + *std::ranges::max_element(a_values.begin(), middle)) / 2.0;
		}

		// Least-squares slope of y over x; none below two distinct x.
		std::optional<double> Slope(std::span<const std::pair<double, double>> a_points)
		{
			if (a_points.size() < 2)
				return std::nullopt;
			const auto n = static_cast<double>(a_points.size());
			double meanX = 0.0, meanY = 0.0;
			for (const auto& [x, y] : a_points) {
				meanX += x / n;
				meanY += y / n;
			}
			double covariance = 0.0, variance = 0.0;
			for (const auto& [x, y] : a_points) {
				covariance += (x - meanX) * (y - meanY);
				variance += (x - meanX) * (x - meanX);
			}
			return variance > 0.0 ? std::optional{ covariance / variance } : std::nullopt;
		}

		nlohmann::json SnapshotJson(const std::map<Feature*, toml::table>& a_snapshot)
		{
			auto result = nlohmann::json::object();
			for (const auto& [feature, values] : a_snapshot) {
				auto& output = result[std::string(feature->GetName())];
				output = nlohmann::json::object();
				for (const auto& [key, node] : values) {
					if (const auto* boolean = node.as_boolean())
						output[std::string(key.str())] = boolean->get();
					else if (const auto* integer = node.as_integer())
						output[std::string(key.str())] = integer->get();
					else if (const auto* number = node.as_floating_point())
						output[std::string(key.str())] = number->get();
					else if (const auto* text = node.as_string())
						output[std::string(key.str())] = text->get();
				}
			}
			return result;
		}

		nlohmann::json OwnershipJson(const feature_config::ShaderOwnershipConfig& a_ownership)
		{
			auto targets = nlohmann::json::object();
			for (const auto& target : engine::GetShaderInjectionTargets())
				targets[std::string(target.name)] = a_ownership.targets[target.id];
			return { { "enable_shaders", a_ownership.enableShaders }, { "targets", std::move(targets) } };
		}
	}

	ABComparison::Progress ABComparison::GetProgress() const noexcept
	{
		return { _testing, _restorePending, ScriptedRunning(), std::min(_windowsDone + 1, _windowLimit), _windowLimit, _variantB,
			_testing ? std::max(0.0, _testInterval - (Util::GetNowSecs() - _lastSwitch)) : 0.0 };
	}

	std::optional<ABComparison::Summary> ABComparison::Summarize() const
	{
		if (!_aggregator.HasResults())
			return std::nullopt;
		Summary summary;
		summary.frames = _aggregator.GetTotalFrameCount();
		summary.duration = _aggregator.GetTotalTestDuration();
		const auto& intervals = _aggregator.GetIntervals();
		std::vector<double> deltas;
		std::vector<std::pair<double, double>> currentWindows;
		for (std::size_t index = 0; index < intervals.size(); ++index) {
			const auto& interval = intervals[index];
			const auto mean = WindowMean(interval);
			if (interval.variant == ABVariant::B && mean) {
				const std::chrono::duration<double, std::ratio<60>> elapsed = interval.startTime - intervals.front().startTime;
				currentWindows.emplace_back(elapsed.count(), *mean);
			}
			// Windows pair in order, (B, A) then (A, B).
			if (index % 2) {
				const auto& first = intervals[index - 1];
				const auto firstMean = WindowMean(first);
				if (mean && firstMean && first.variant != interval.variant)
					deltas.push_back(interval.variant == ABVariant::B ? *mean - *firstMean : *firstMean - *mean);
			}
			++summary.windows;
			summary.excluded += interval.excludedFrames;
		}
		summary.pairs = static_cast<int>(deltas.size());
		summary.comparable = !deltas.empty();
		if (summary.comparable) {
			const auto n = static_cast<double>(deltas.size());
			const double average = std::accumulate(deltas.begin(), deltas.end(), 0.0) / n;
			summary.delta = static_cast<float>(average);
			summary.deltaMedian = static_cast<float>(Median(deltas));
			if (deltas.size() >= 2) {
				double squares = 0.0;
				for (const auto delta : deltas)
					squares += (delta - average) * (delta - average);
				summary.deltaStdErr = static_cast<float>(std::sqrt(squares / (n - 1.0) / n));
			}
		}
		if (const auto slope = Slope(currentWindows))
			summary.driftPerMinute = static_cast<float>(*slope);
		for (const auto& row : _aggregator.GetAggregatedResults()) {
			if (row.shaderType != -1 || !summary.comparable)
				continue;
			summary.meanA = row.meanA;
			summary.meanB = row.meanB;
			summary.medianA = row.medianA;
			summary.medianB = row.medianB;
			summary.fpsA = Util::CalcFPS(row.meanA);
			summary.fpsB = Util::CalcFPS(row.meanB);
		}
		summary.validPercent = summary.frames + summary.excluded > 0 ? 100.0f * static_cast<float>(summary.frames) / static_cast<float>(summary.frames + summary.excluded) : 0.0f;
		const bool capped = _cappedFrames * 2 > _measuredFrames;
		summary.validity = summary.comparable && summary.frames >= kMinimumSamplesForValidity && summary.duration >= kMinimumTestDuration &&
		                           summary.validPercent >= kMinimumValidFramesPercent ?
		                       (capped ? Validity::kCapped : Validity::kValid) :
		                   summary.comparable && summary.frames >= kMinimumSamplesForMarginal && summary.duration >= kMinimumDurationForMarginal ? (capped ? Validity::kCapped : Validity::kMarginal) :
		                                                                                                                                           Validity::kInsufficient;
		return summary;
	}

	void ABComparison::CaptureBaseline()
	{
		_baseline = Capture();
		_a = _b = {};
		_aggregator.Clear();
		_lastSummary.reset();
		_measuredFrames = _cappedFrames = 0;
		_scripted = false;
		_testError.clear();
	}

	void ABComparison::Abort(std::string_view a_reason) noexcept
	{
		_testError = a_reason;
		L->error("A/B test stopped: {}", _testError);
		render::PostToFrame([this] {
			try {
				SetInterval(0);
			} catch (const std::exception&) {
				// The stop path already recorded the failed restoration.
			}
		});
		Menu::ShowToast(_testError, 8.0f, dmui::Severity::kError, std::string(_owner.GetDisplayName()));
	}

	void ABComparison::Fail(std::string a_message)
	{
		_testError = std::move(a_message);
		Menu::ShowToast(_testError, 6.0f, dmui::Severity::kError, std::string(_owner.GetDisplayName()));
	}

	ABComparison::State ABComparison::Capture()
	{
		State state;
		state.ownership = engine::GetShaderOwnershipConfig();
		for (auto* feature : FeatureManager::Get().GetAll()) {
			auto values = FeatureManager::Get().SnapshotLiveSettings(*feature, true);
			if (!feature->IsHealthy() || !values)
				continue;
			state.live.emplace(feature, std::move(*values));
		}
		return state;
	}

	void ABComparison::Apply(const State& a_state, bool a_restoring)
	{
		auto& manager = FeatureManager::Get();
		if (a_state.ownership != engine::GetShaderOwnershipConfig())
			manager.ApplyShaderOwnership(a_state.ownership);
		const cs::settings::ComparisonKey key{};
		std::vector<cs::settings::PreparedLiveSettings> prepared;
		for (const auto& [feature, values] : a_state.live) {
			if (!a_restoring && !feature->IsHealthy())
				throw std::runtime_error(std::format("{} is no longer healthy", feature->GetName()));
			// Re-preparing runs finalize hooks and bumps versions, which skews timings.
			if (!a_restoring && manager.SnapshotLiveSettings(*feature, true) == values)
				continue;
			std::string error;
			auto value = manager.PrepareLiveSettings(*feature, values, cs::settings::Scope::kImmediate, cs::settings::Persist::kNo, "ABComparison::Finalize", error, &key);
			if (!value)
				throw std::runtime_error(std::format("{}: {}", feature->GetName(), error));
			if (a_restoring && !feature->IsHealthy())
				value->finalize = {};
			prepared.push_back(std::move(*value));
		}
		cs::settings::ApplyPreparedLiveSettings(prepared);
	}

	void ABComparison::Begin(State a_a, State a_b, std::string a_labelA, std::string a_labelB, int a_interval, int a_windowLimit, double a_settleSeconds)
	{
		_a = std::move(a_a);
		_b = std::move(a_b);
		_labelA = std::move(a_labelA);
		_labelB = std::move(a_labelB);
		_aggregator.Clear();
		_lastSummary.reset();
		_measuredFrames = _cappedFrames = 0;
		auto describe = [](const State& a_state) {
			auto json = SnapshotJson(a_state.live);
			json["ShaderOwnership"] = OwnershipJson(a_state.ownership);
			return json;
		};
		_aggregator.SetSettingsA(describe(_a));
		_aggregator.SetSettingsB(describe(_b));
		_variantB = true;
		_windowsDone = 0;
		_windowLimit = a_windowLimit;
		_scripted = a_windowLimit > 0;
		_settleSeconds = a_settleSeconds;
		_framesSinceSwitch = 0;
		_aggregator.OnABSwitch(ABVariant::B);
		_lastSwitch = Util::GetNowSecs();
		_testInterval = a_interval;
		_testError.clear();
		_testing = true;
		cs::settings::liveComparisonActive = true;
	}

	void ABComparison::SetInterval(int a_interval)
	{
		if (!a_interval) {
			if (_testing || _restorePending) {
				try {
					Apply(_b, true);
				} catch (const std::exception& error) {
					// Leave the run so shaders stop toggling; a retry restores.
					const auto message = std::format("{} restoration failed: {}", _labelB, error.what());
					_testError += (_testError.empty() ? "" : "; ") + message;
					L->error("{}", _testError);
					_testing = false;
					_restorePending = true;
					_testInterval = 0;
					_aggregator.OnTestEnd();
					throw std::runtime_error(message);
				}
				_aggregator.OnTestEnd();
				_lastSummary = Summarize();
				if (_scripted)
					LogSummary();
			}
			_testing = false;
			_restorePending = false;
			cs::settings::liveComparisonActive = false;
			_testInterval = 0;
			return;
		}
		if (_restorePending)
			throw std::runtime_error(std::format("Restore {} before starting another comparison", _labelB));
		if (_testing) {
			if (_scripted)
				throw std::runtime_error("A scripted comparison is running; stop it first");
			_testInterval = a_interval;
			_testError.clear();
			return;
		}
		if (_baseline.live.empty())
			throw std::runtime_error("No healthy live-effect settings are available for A/B testing");
		auto test = Capture();
		if (test.live.size() != _baseline.live.size())
			throw std::runtime_error("Loaded features changed; capture a new USER baseline");
		for (const auto& [feature, values] : test.live) {
			(void)values;
			if (!_baseline.live.contains(feature))
				throw std::runtime_error("Loaded features changed; capture a new USER baseline");
		}
		if (test == _baseline)
			throw std::runtime_error("USER and TEST live settings are identical");
		Begin(_baseline, std::move(test), "USER", "TEST", a_interval, 0, RunOptions{}.settleSeconds);
	}

	void ABComparison::StartRun(const Variant& a_variant, const RunOptions& a_options, std::string a_labelA, std::string a_labelB)
	{
		if (_testing || _restorePending)
			throw std::runtime_error("A comparison is already running");
		if (a_options.windowSeconds < 1 || a_options.cycles < 1)
			throw std::runtime_error("A run needs at least one cycle of one-second windows");
		if (a_options.settleSeconds < kMinSettleSeconds || a_options.settleSeconds >= a_options.windowSeconds) {
			throw std::runtime_error(std::format("settleSeconds must be from {} up to but not including windowSeconds ({})",
				kMinSettleSeconds, a_options.windowSeconds));
		}
		const cs::settings::ComparisonKey pass{};
		auto current = Capture();
		auto variant = current;
		for (const auto& [feature, overrides] : a_variant.settings) {
			const auto live = variant.live.find(feature);
			if (live == variant.live.end())
				throw std::runtime_error(std::format("{} has no live settings to compare (not loaded or not healthy)", feature->GetName()));
			for (const auto& [key, node] : overrides) {
				if (!live->second.contains(key))
					throw std::runtime_error(std::format("{}.{} is not a comparable live setting", feature->GetName(), key.str()));
				live->second.insert_or_assign(key, node);
			}
			if (std::string error; !FeatureManager::Get().PrepareLiveSettings(*feature, live->second, cs::settings::Scope::kImmediate, cs::settings::Persist::kNo, "ABComparison::StartRun", error, &pass))
				throw std::runtime_error(std::format("{}: {}", feature->GetName(), error));
		}
		if (a_variant.ownership)
			variant.ownership = *a_variant.ownership;
		if (variant == current)
			throw std::runtime_error("The variant changes nothing from the current state");
		Begin(std::move(variant), std::move(current), std::move(a_labelA), std::move(a_labelB), a_options.windowSeconds, a_options.cycles * 2, a_options.settleSeconds);
	}

	void ABComparison::StartCostRun(const RunOptions& a_options)
	{
		if (!engine::GetShaderOwnershipConfig().enableShaders)
			throw std::runtime_error("Custom shaders are already off; turn them on to measure their cost");
		auto ownership = engine::GetShaderOwnershipConfig();
		ownership.enableShaders = false;
		StartRun({ .ownership = ownership }, a_options, "CS off", "CS on");
	}

	void ABComparison::Update(double a_now, const std::vector<DrawCallRow>& a_rows, bool a_capped)
	{
		if (!_testing)
			return;
		for (const auto& [feature, values] : _b.live) {
			(void)values;
			if (!feature->IsHealthy())
				throw std::runtime_error(std::format("{} was quarantined", feature->GetName()));
		}
		++_framesSinceSwitch;
		if (_framesSinceSwitch >= kSettleFrames && a_now - _lastSwitch >= _settleSeconds) {
			++_measuredFrames;
			_cappedFrames += a_capped;
			// Per-type rows freeze without draw profiling; scripted runs keep Total.
			if (!_scripted) {
				_aggregator.OnFrame(a_rows);
			} else if (const auto total = std::ranges::find(a_rows, -1, &DrawCallRow::shaderType); total != a_rows.end()) {
				_aggregator.OnFrame({ *total });
			}
		}
		if (a_now - _lastSwitch > static_cast<double>(_testInterval)) {
			++_windowsDone;
			if (_scripted && _windowsDone >= _windowLimit) {
				SetInterval(0);
				return;
			}
			if (const bool variantB = WindowIsB(_windowsDone); variantB != _variantB) {
				Apply(variantB ? _b : _a);
				_variantB = variantB;
			}
			_aggregator.OnABSwitch(_variantB ? ABVariant::B : ABVariant::A);
			_lastSwitch = a_now;
			_framesSinceSwitch = 0;
		}
	}

	void ABComparison::LogSummary() const
	{
		if (!_lastSummary)
			return;
		const auto& summary = *_lastSummary;
		if (!summary.comparable) {
			L->info("{} vs {}: not measured, {} windows, {}", _labelB, _labelA, summary.windows, ValidityName(summary.validity));
			return;
		}
		L->info("{} vs {}: {} {:.2f} ms ({:.1f} FPS), {} {:.2f} ms ({:.1f} FPS), {}, {} windows, {}",
			_labelB, _labelA, _labelB, summary.meanB, summary.fpsB, _labelA, summary.meanA, summary.fpsA, DescribeDelta(summary),
			summary.windows, ValidityName(summary.validity));
	}

	std::string ABComparison::DescribeDelta(const Summary& a_summary)
	{
		auto text = std::format("delta {:+.2f}{} ms (median {:+.2f}, {} pairs)", a_summary.delta,
			a_summary.deltaStdErr ? std::format(" \u00b1 {:.2f}", *a_summary.deltaStdErr) : std::string{},
			a_summary.deltaMedian, a_summary.pairs);
		if (a_summary.driftPerMinute)
			text += std::format(", drift {:+.2f} ms/min", *a_summary.driftPerMinute);
		return text;
	}

	std::string ABComparison::CostHelp() const
	{
		std::string unaffected;
		for (auto* feature : FeatureManager::Get().GetAll()) {
			if (!feature->IsActive())
				continue;
			if (!feature->FollowsShaderOwnership())
				unaffected += std::format("{}{}", unaffected.empty() ? "" : ", ", feature->GetDisplayName());
		}
		const RunOptions options;
		return std::format(
			"Compares our shaders on and off in {} second steps, {} of each. Off still has some of our cost{}, so removing the mod can gain more.",
			options.windowSeconds, options.cycles,
			unaffected.empty() ? "" : std::format(", and these features stay on ({})", unaffected));
	}

	std::expected<void, std::string> ABComparison::Try(const std::function<void()>& a_action)
	{
		try {
			a_action();
		} catch (const std::exception& error) {
			return std::unexpected(error.what());
		}
		return {};
	}

	void ABComparison::Attempt(std::function<void()> a_action)
	{
		render::PostToFrame([this, action = std::move(a_action)] {
			if (auto result = Try(action); !result)
				Fail(std::move(result.error()));
		});
	}

	void ABComparison::DrawControls()
	{
		ui::Text("Capture USER before editing TEST. Set the interval to 0 to restore TEST.", { .wrap = true });
		if (_restorePending && ui::DrawButtonField({ "overlay-ab-restore", { .label = std::format("{} Restoration", _labelB) } }, "Retry"))
			Attempt([this] { SetInterval(0); });
		if (ui::DrawButtonField({ "overlay-ab-baseline", { .label = "USER Baseline" } }, "Capture", !_testing && !_restorePending))
			CaptureBaseline();
		const ui::Disabled disabled{ ScriptedRunning() };
		int interval = _testInterval;
		if (ui::EditSetting({ "overlay-ab-test-interval", { .label = "A/B Test Interval" } }, interval, 0, cs::settings::Range{ 0, 10 }).changed)
			Attempt([this, interval] { SetInterval(interval); });
	}

	void ABComparison::DrawCostControls()
	{
		if (ui::DrawButtonField({ "overlay-ab-cost", { .label = "CS cost" } }, "Measure", !_testing && !_restorePending))
			Attempt([this] { StartCostRun(RunOptions{}); });
		if (ScriptedRunning() && ui::DrawButtonField({ "overlay-ab-stop", { .label = "Scripted Comparison" } }, "Stop"))
			Attempt([this] { SetInterval(0); });
		ui::Text(CostHelp(), { .wrap = true });
	}

	bool ABComparison::DrawResults()
	{
		if (_testing) {
			const auto progress = GetProgress();
			ui::Text(std::format("Variant {} ({}): {:.1f} seconds left", _variantB ? "B" : "A", _variantB ? _labelB : _labelA, progress.windowSecondsLeft));
			if (progress.scripted)
				ui::Text(std::format("Window {} of {}", progress.window, progress.windows));
		}
		std::vector<std::string> changes;
		for (const auto& [feature, values] : _b.live) {
			const auto baseline = _a.live.find(feature);
			if (baseline == _a.live.end())
				continue;
			for (const auto& [key, value] : values) {
				const auto* original = baseline->second.get(key);
				if (original && toml::node_view<const toml::node>{ original } == toml::node_view<const toml::node>{ &value })
					continue;
				std::ostringstream text;
				text << feature->GetName() << "." << key.str() << ": ";
				if (original)
					original->visit([&](const auto& node) { text << node; });
				text << " -> ";
				value.visit([&](const auto& node) { text << node; });
				changes.push_back(text.str());
			}
		}
		const auto& ownershipA = _a.ownership;
		const auto& ownershipB = _b.ownership;
		if (ownershipA.enableShaders != ownershipB.enableShaders)
			changes.push_back(std::format("ShaderOwnership.enable_shaders: {} -> {}", ownershipA.enableShaders, ownershipB.enableShaders));
		for (const auto& target : engine::GetShaderInjectionTargets()) {
			if (ownershipA.targets[target.id] != ownershipB.targets[target.id])
				changes.push_back(std::format("ShaderOwnership.targets.{}: {} -> {}", target.name, ownershipA.targets[target.id], ownershipB.targets[target.id]));
		}
		if (!changes.empty()) {
			const auto title = std::format("Changes from {}", _labelA);
			if (const ui::Section section{ "overlay-ab-changes", { .title = title, .count = static_cast<std::uint32_t>(changes.size()), .collapsible = true, .collapsed = true } }; section) {
				for (const auto& change : changes)
					ui::Text(change);
			}
		}
		if (!_testError.empty())
			ui::Text(std::format("A/B error: {}", _testError));
		const auto summary = Summarize();
		if (!summary)
			return _testing || !changes.empty() || !_testError.empty();
		if (_scripted && summary->comparable) {
			ui::Text(std::format("{} minus {} per frame: {} ({:.2f} ms / {:.1f} FPS {}, {:.2f} ms / {:.1f} FPS {})",
						 _labelB, _labelA, DescribeDelta(*summary),
						 summary->meanB, summary->fpsB, _labelB, summary->meanA, summary->fpsA, _labelA),
				{ .wrap = true });
		}
		ui::Text(std::format("{}: {} frames, {:.1f} seconds, {} excluded, {:.1f}% valid", ValidityName(summary->validity),
			summary->frames, summary->duration, summary->excluded, summary->validPercent));
		if (_scripted)
			return true;
		const ui::Table table{ "ABResults", { .sortable = true, .columns = {
																	{ .label = "Shader Type" },
																	{ .label = "A Avg", .descending = true },
																	{ .label = "B Avg", .descending = true },
																	{ .label = "Delta", .defaultSort = true, .descending = true },
																	{ .label = "A Median", .descending = true },
																	{ .label = "B Median", .descending = true },
																	{ .label = "Median Delta", .descending = true },
																} } };
		if (!table)
			return true;
		auto rows = _aggregator.GetAggregatedResults();
		SortRows(rows, table, [](const AggregatedDrawCallStats& a_row, std::uint32_t a_column) {
			switch (a_column) {
			case 1:
				return a_row.meanA;
			case 2:
				return a_row.meanB;
			case 4:
				return a_row.medianA;
			case 5:
				return a_row.medianB;
			case 6:
				return a_row.medianB - a_row.medianA;
			default:
				return a_row.delta;
			}
		});
		for (const auto& row : rows) {
			table.Next();
			ui::Text(row.label);
			const bool hasA = row.frameCountA > 0, hasB = row.frameCountB > 0;
			const auto value = [&](bool a_available, auto a_draw) {
				table.Next();
				if (a_available)
					a_draw();
				else
					ui::Text("-");
				if (row.shaderType == -1 && hasA && hasB)
					ui::TooltipText(std::format("A ({}): {:.2f} FPS; B ({}): {:.2f} FPS", _labelA, Util::CalcFPS(row.meanA), _labelB, Util::CalcFPS(row.meanB)));
			};
			const auto compare = [&](float a_a, float a_b) {
				const bool both = hasA && hasB;
				value(hasA, [&] { DrawMilliseconds(a_a, both ? ComparisonTone(a_a, a_b) : ui::Tone::kInherit); });
				value(hasB, [&] { DrawMilliseconds(a_b, both ? ComparisonTone(a_b, a_a) : ui::Tone::kInherit); });
				value(both, [&] { DrawDelta(a_a, a_b); });
			};
			compare(row.meanA, row.meanB);
			compare(row.medianA, row.medianB);
		}
		return true;
	}
}
