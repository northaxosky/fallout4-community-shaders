#include "Feature.h"

#include "Compat/Compat.h"
#include "Log.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"
#include "Render/FrameThread.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Settings/FeatureConfig.h"
#include "Settings/FeatureKeys.h"
#include "Settings/SettingsRegistry.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace
{
	auto* L = cs::log::Get("cs");

	template <class Callback>
	void DispatchRuntimeCallbacks(
		cs::FeatureManager& a_manager,
		std::string_view a_phase,
		Callback&& a_callback) noexcept
	{
		for (auto* feature : a_manager.GetAll()) {
			if (!feature) {
				continue;
			}
			a_manager.RunRuntimeCallback(*feature, a_phase, [&] {
				a_callback(*feature);
			});
		}
	}

	void ConfigureSections(const cs::Feature& a_feature, const toml::table& a_stored)
	{
		std::vector<std::string> warnings;
		const auto base = cs::feature_config::GetBaseFeature(a_feature.GetConfigKey()).value_or(toml::table{});
		for (auto* section : a_feature.KeyedSections())
			section->Configure(a_stored, warnings, base);
		for (const auto& warning : warnings)
			L->warn("{}", warning);
	}

	// Restart-only values become pending, never live.
	void ReloadStored(cs::Feature& a_feature)
	{
		const auto stored = cs::feature_config::GetFeature(a_feature.GetConfigKey());
		if (auto* live = a_feature.GetLiveSettings())
			live->ReloadNext(stored ? &*stored : nullptr);
		ConfigureSections(a_feature, stored.value_or(toml::table{}));
	}

	bool PersistEnabled(cs::Feature& a_feature)
	{
		const auto result = cs::feature_config::UpdateFeatureEnabled(a_feature.GetConfigKey(), a_feature.IsSwitchedOn());
		if (!result)
			a_feature.Log()->error("Failed to save enabled state: {}", result.error);
		return result.success;
	}
}

namespace cs
{
	bool Feature::IsInstalled() const
	{
		return AlwaysLoaded() || feature_config::GetFeature(GetConfigKey()).has_value();
	}

	ActivationResult Feature::Activate()
	{
		ResetLoadFailure();
		Load();
		if (HasLoadFailed()) {
			return ActivationResult::Failed(LoadFailureReason());
		}
		return ActivationResult::Active();
	}

	void Feature::SetInput(std::atomic_bool& a_input, bool a_value) noexcept
	{
		const bool before = IsEnabled();
		a_input.store(a_value, std::memory_order_release);
		if (IsEnabled() != before)
			OnEnabledChanged(!before);
	}

	void Feature::SetSuspended(bool a_suspended) noexcept
	{
		SetInput(_suspended, a_suspended);
	}

	spdlog::logger* Feature::Log() const
	{
		if (_log) {
			return _log;
		}

		const auto loggerName = "cs.feature." + REX::STR::TO_LOWER(GetName());
		_log = cs::log::Get(loggerName.c_str());
		return _log;
	}

	FeatureManager& FeatureManager::Get()
	{
		static FeatureManager instance;
		return instance;
	}

	Feature* FeatureManager::Find(std::string_view a_name) const noexcept
	{
		const auto found = std::ranges::find(_registeredFeatures, a_name, [](const Feature* a_feature) { return a_feature->GetName(); });
		return found == _registeredFeatures.end() ? nullptr : *found;
	}

	void FeatureManager::Register(Feature* a_feature)
	{
		if (std::find(_registeredFeatures.begin(), _registeredFeatures.end(), a_feature) != _registeredFeatures.end()) {
			return;
		}

		if (Find(a_feature->GetName())) {
			return;
		}

		_registeredFeatures.push_back(a_feature);
		std::ranges::stable_sort(_registeredFeatures, {}, [](const Feature* feature) {
			return std::ranges::find(feature_config::kAllFeatureKeys, feature->GetConfigKey()) -
			       feature_config::kAllFeatureKeys.begin();
		});
	}

	bool FeatureManager::PrepareRuntimeCallback(Feature& a_feature, std::string_view) noexcept
	{
		return a_feature.IsHealthy();
	}

	bool FeatureManager::PrepareMenuCallback(Feature& a_feature, std::string_view a_phase) noexcept
	{
		if (a_feature.IsHealthy()) {
			return PrepareRuntimeCallback(a_feature, a_phase);
		}
		return a_feature._runtimeState.load(std::memory_order_acquire) == FeatureRuntimeState::kInactive;
	}

	void FeatureManager::QuarantineRuntimeCallback(
		Feature& a_feature,
		std::string_view a_phase,
		std::string_view a_reason) noexcept
	{
		if (!a_feature.BeginRuntimeQuarantine()) {
			return;
		}

		a_feature.OnRuntimeQuarantined(a_phase, a_reason);
		try {
			const auto phase = a_phase.empty() ? std::string_view("runtime callback") : a_phase.substr(0, 64);
			const auto reason = a_reason.empty() ? std::string_view("unknown failure") : a_reason.substr(0, 256);
			std::string detail;
			detail.reserve(phase.size() + reason.size() + 96);
			detail.append("Runtime phase '");
			detail.append(phase);
			detail.append("' quarantined: ");
			detail.append(reason);
			detail.append(". Partial hooks/resources may remain; restart required.");
			a_feature.SetRuntimeState(FeatureRuntimeState::kDegraded, std::move(detail));

			try {
				L->error("Feature {} degraded: {}", a_feature.GetName(), a_feature.GetState().detail);
			} catch (...) {
			}
		} catch (...) {
			try {
				a_feature.SetRuntimeState(FeatureRuntimeState::kDegraded, "Runtime quarantine; restart required");
			} catch (...) {
			}
			try {
				L->error("Feature runtime callback quarantined; restart required");
			} catch (...) {
			}
		}
	}

	std::optional<toml::table> FeatureManager::SnapshotLiveSettings(const Feature& a_feature, bool a_forComparison) const
	{
		toml::table snapshot;
		const std::vector<std::string_view>* skipped = nullptr;
		if (auto* live = a_feature.GetLiveSettings()) {
			if (!live->shared)
				return std::nullopt;
			snapshot = live->Snapshot();
			skipped = &live->notComparable;
			if (a_feature.SupportsEnableToggle())
				snapshot.insert_or_assign("enabled", a_feature.IsSwitchedOn());
		} else if (a_feature.SupportsEnableToggle()) {
			snapshot.insert_or_assign("enabled", a_feature.IsSwitchedOn());
		} else {
			return std::nullopt;
		}
		if (a_forComparison && skipped) {
			for (const auto key : *skipped)
				snapshot.erase(key);
		}
		return snapshot;
	}

	std::optional<settings::PreparedLiveSettings> FeatureManager::PrepareLiveSettings(
		Feature& a_feature,
		const toml::table& a_values,
		settings::Scope a_scope,
		settings::Persist a_persist,
		std::string_view a_phase,
		std::string& a_error,
		const settings::ComparisonKey* a_key)
	{
		render::CheckFrameBoundary("FeatureManager::PrepareLiveSettings");
		auto* live = a_feature.GetLiveSettings();
		if ((!live || live->shared) && settings::liveComparisonActive.load(std::memory_order_acquire) && !a_key) {
			a_error = settings::kComparisonRefusal;
			return std::nullopt;
		}

		std::optional<settings::PreparedLiveSettings> value;
		if (!live && !a_feature.SupportsEnableToggle()) {
			a_error = "feature has no live settings";
			return std::nullopt;
		}
		toml::table rest = a_values;
		std::optional<bool> enabled;
		if (a_feature.SupportsEnableToggle()) {
			bool requested = a_feature.IsSwitchedOn();
			if (!settings::AcceptSetting(feature_config::ReadBool(a_values, "enabled", requested), "enabled", "boolean", a_error))
				return std::nullopt;
			if (a_values.contains("enabled"))
				enabled = requested;
			rest.erase("enabled");
		}
		if (live) {
			value = live->Prepare(rest, a_scope, a_persist, a_error);
			if (!value)
				return std::nullopt;
		} else {
			value.emplace();
		}
		if (enabled) {
			value->swap = [feature = &a_feature, requested = *enabled, inner = std::move(value->swap)]() mutable {
				if (inner)
					inner();
				const bool previous = feature->_enabled.load(std::memory_order_acquire);
				feature->SetInput(feature->_enabled, requested);
				requested = previous;
			};
			if (a_persist != settings::Persist::kNo) {
				value->persist = [feature = &a_feature, inner = std::move(value->persist)] {
					const bool saved = inner ? inner() : true;
					return PersistEnabled(*feature) && saved;
				};
			}
		}

		if (value->finalize) {
			value->finalize = [this, feature = &a_feature, phase = std::string(a_phase), finalize = std::move(value->finalize)] {
				if (PrepareRuntimeCallback(*feature, phase))
					QuarantineOnThrow(*feature, phase, finalize);
			};
		}
		if (value->persist) {
			value->persist = [this, feature = &a_feature, phase = std::string(a_phase), persist = std::move(value->persist)] {
				try {
					return persist();
				} catch (...) {
					QuarantineRuntimeCallback(*feature, phase, util::CurrentExceptionMessage());
				}
				return false;
			};
		}
		return value;
	}

	void FeatureManager::SetBase(const toml::table& a_base)
	{
		feature_config::SetBase(a_base);
		for (auto* feature : _registeredFeatures) {
			const auto base = feature_config::GetBaseFeature(feature->GetConfigKey()).value_or(toml::table{});
			feature->_baseEnabled = base["enabled"].value<bool>();
			if (auto* live = feature->GetLiveSettings())
				live->SetBase(base);
		}
	}

	std::optional<settings::PreparedLiveSettings> FeatureManager::PrepareStored(
		Feature& a_feature,
		const toml::table& a_stored,
		std::string_view a_phase,
		std::string& a_error)
	{
		// The file stores only the player's changes, so absent keys mean the base.
		auto values = settings::DefaultValues(a_feature.GetSettingsSchema());
		values.insert_or_assign("enabled", a_feature.BaseEnabled());
		if (const auto* enabled = a_stored.get("enabled"))
			values.insert_or_assign("enabled", *enabled);
		if (const auto* overrides = a_stored.get_as<toml::table>("settings")) {
			for (const auto& [key, node] : *overrides)
				values.insert_or_assign(key, node);
		}
		return PrepareLiveSettings(a_feature, values, settings::Scope::kImmediate, settings::Persist::kNo, a_phase, a_error);
	}

	void FeatureManager::RecordChange(std::string a_label, std::vector<Feature*> a_features, const std::function<void()>& a_change)
	{
		using util::UndoHistory;
		using Tables = std::vector<toml::table>;
		UndoHistory::Target target{
			.label = std::move(a_label),
			.capture = [features = a_features] {
				Tables tables;
				for (const auto* feature : features) {
					tables.push_back(feature_config::GetFeature(feature->GetConfigKey()).value_or(toml::table{}));
					tables.back().erase("load");
				}
				return UndoHistory::Capture(std::move(tables)); },
			.restore = [this, features = a_features](const UndoHistory::Snapshot& a_snapshot) -> UndoHistory::Result {
				for (const auto& [feature, stored] : std::views::zip(features, UndoHistory::Get<Tables>(a_snapshot))) {
					if (auto restored = RestoreStored(*feature, stored); !restored)
						return restored;
				}
				return {}; }
		};
		_history.Change(std::move(target), a_change);
	}

	void FeatureManager::RecordChange(Feature& a_feature, const std::function<void()>& a_change)
	{
		RecordChange(std::string(a_feature.GetDisplayName()), { &a_feature }, a_change);
	}

	std::expected<void, std::string> FeatureManager::RestoreStored(Feature& a_feature, const toml::table& a_stored)
	{
		if (settings::liveComparisonActive.load(std::memory_order_acquire))
			return std::unexpected(std::string(settings::kComparisonRefusal));
		try {
			std::string error;
			auto prepared = PrepareStored(a_feature, a_stored, "RestoreStored", error);
			if (!prepared)
				return std::unexpected(std::move(error));
			prepared->persist = [&] {
				const auto written = feature_config::RestoreFeature(a_feature.GetConfigKey(), a_stored);
				error = written.error;
				return written.success;
			};
			if (!settings::ApplyPreparedLiveSettings(std::span{ &*prepared, 1 }))
				return std::unexpected(std::move(error));
			ReloadStored(a_feature);
		} catch (...) {
			return std::unexpected(util::CurrentExceptionMessage());
		}
		return {};
	}

	bool FeatureManager::CommitLiveSettings(
		Feature& a_feature,
		const toml::table& a_values,
		settings::Scope a_scope,
		settings::Persist a_persist,
		std::string_view a_phase,
		std::string& a_error,
		bool a_undoable)
	{
		bool committed = false;
		const auto commit = [&] {
			auto prepared = PrepareLiveSettings(a_feature, a_values, a_scope, a_persist, a_phase, a_error);
			if (!prepared)
				return;
			std::array transaction{ std::move(*prepared) };
			committed = settings::ApplyPreparedLiveSettings(transaction);
			if (!committed)
				a_error = "the changes are live but could not be saved";
		};
		try {
			if (a_undoable && a_persist == settings::Persist::kNow)
				RecordChange(a_feature, commit);
			else
				commit();
		} catch (...) {
			a_error = util::CurrentExceptionMessage();
		}
		return committed;
	}

	bool FeatureManager::RestoreDefaults(Feature& a_feature, std::string& a_error)
	{
		a_feature.RestoreDefaultSettings();
		toml::table values;
		if (auto* live = a_feature.GetLiveSettings())
			values = live->Defaults();
		if (a_feature.SupportsEnableToggle())
			values.insert_or_assign("enabled", a_feature.BaseEnabled());
		return CommitLiveSettings(a_feature, values, settings::Scope::kAll, settings::Persist::kNow, "RestoreDefaults", a_error);
	}

	void FeatureManager::CommitEdits(Feature& a_feature, bool a_pageExit)
	{
		auto* live = a_feature.GetLiveSettings();
		if (!live || !live->QueueEdits(a_pageExit))
			return;
		render::PostToFrame([this, feature = &a_feature, live] {
			const auto pending = live->TakePending();
			if (!pending)
				return;
			std::string error;
			if (!CommitLiveSettings(*feature, pending->values, settings::Scope::kAll, pending->persist, "DearModdingUI::CommitEdits", error)) {
				L->warn("{} settings commit failed: {}", feature->GetName(), error);
				live->Resync();
			}
		});
	}

	bool FeatureManager::SaveFeature(Feature& a_feature)
	{
		if (auto* live = a_feature.GetLiveSettings()) {
			const bool saved = live->Save();
			return (!a_feature.SupportsEnableToggle() || PersistEnabled(a_feature)) && saved;
		}
		return !a_feature.SupportsEnableToggle() || PersistEnabled(a_feature);
	}

	bool FeatureManager::SaveAllSettings(std::string& a_error)
	{
		constexpr std::string_view phase = "SaveAllSettings";
		if (settings::liveComparisonActive.load(std::memory_order_acquire)) {
			a_error = settings::kComparisonRefusal;
			return false;
		}
		std::string failed;
		for (auto* feature : _registeredFeatures) {
			if (!PrepareMenuCallback(*feature, phase))
				continue;
			try {
				if (SaveFeature(*feature))
					continue;
			} catch (...) {
				L->error("{} {} threw: {}", phase, feature->GetName(), util::CurrentExceptionMessage());
			}
			failed += (failed.empty() ? "" : ", ");
			failed += feature->GetName();
		}
		if (!failed.empty())
			a_error = "failed to save: " + failed;
		return failed.empty();
	}

	bool FeatureManager::LoadAllSettings(std::string& a_error)
	{
		if (settings::liveComparisonActive.load(std::memory_order_acquire)) {
			a_error = settings::kComparisonRefusal;
			return false;
		}
		const auto reloaded = feature_config::Reload();
		if (reloaded.status != feature_config::FileLoadStatus::kParsed &&
			reloaded.status != feature_config::FileLoadStatus::kMissing) {
			a_error = reloaded.error;
			return false;
		}
		for (const auto& warning : reloaded.warnings)
			L->warn("{}", warning);
		// Unloaded features too, so a later save does not write their old values.
		std::vector<Feature*> features;
		std::ranges::copy_if(_registeredFeatures, std::back_inserter(features),
			[&](Feature* a_feature) { return PrepareMenuCallback(*a_feature, "LoadAllSettings"); });
		std::vector<settings::PreparedLiveSettings> prepared;
		for (auto* feature : features) {
			if (!feature->SharesLiveSettings())
				continue;
			std::string error;
			auto value = PrepareStored(
				*feature, feature_config::GetFeature(feature->GetConfigKey()).value_or(toml::table{}), "LoadAllSettings::Finalize", error);
			if (!value) {
				a_error = std::format("{}: {}", feature->GetName(), error);
				return false;
			}
			prepared.push_back(std::move(*value));
		}
		try {
			(void)settings::ApplyPreparedLiveSettings(prepared);
		} catch (...) {
			a_error = util::CurrentExceptionMessage();
			return false;
		}
		for (auto* feature : features)
			ReloadStored(*feature);
		_history.Clear();
		ApplyShaderOwnership(feature_config::ParseShaderOwnership(reloaded.root).config);
		return true;
	}

	bool FeatureManager::ResetAllSettings(std::string& a_error)
	{
		constexpr std::string_view phase = "ResetAllSettings";
		if (settings::liveComparisonActive.load(std::memory_order_acquire)) {
			a_error = settings::kComparisonRefusal;
			return false;
		}
		std::string failed;
		for (auto* feature : GetAll()) {
			if (!feature->HasResettableSettings() || !PrepareRuntimeCallback(*feature, phase))
				continue;
			std::string reason;
			try {
				if (RestoreDefaults(*feature, reason))
					continue;
			} catch (...) {
				reason = util::CurrentExceptionMessage();
			}
			failed += std::format("{}{}: {}", failed.empty() ? "" : "; ", feature->GetName(), reason);
		}
		a_error = failed;
		return failed.empty();
	}

	bool FeatureManager::ApplyDebugViews(
		std::span<const FeatureDebugSelection> a_selections)
	{
		render::CheckFrameBoundary("FeatureManager::ApplyDebugViews");
		std::unordered_map<Feature*, std::uint32_t> selected;
		Feature* fullscreen = nullptr;
		auto healthy = GetAll();
		for (const auto& selection : a_selections) {
			if (selection.feature.empty() || selection.view.empty())
				return false;
			const auto featureIt = std::ranges::find(
				healthy, selection.feature, &Feature::GetName);
			if (featureIt == healthy.end())
				return false;
			const auto views = (*featureIt)->GetDebugViews();
			const auto viewIt = std::ranges::find(
				views, selection.view, &FeatureDebugView::id);
			if (viewIt == views.end() || selected.contains(*featureIt))
				return false;
			if (viewIt->kind == FeatureDebugViewKind::kFullscreen) {
				if (fullscreen)
					return false;
				fullscreen = *featureIt;
			}
			selected.emplace(*featureIt, static_cast<std::uint32_t>(viewIt - views.begin()) + 1);
		}

		_fullscreenDebugFeature.store(nullptr, std::memory_order_release);
		std::vector<engine::ShaderInjectionTarget> changedTargets;
		for (auto* feature : _registeredFeatures) {
			if (!feature)
				continue;
			const auto selection = selected.find(feature);
			const auto previous = feature->_debugView.exchange(
				selection == selected.end() ? 0 : selection->second, std::memory_order_acq_rel);
			feature->OnDebugViewSelected(previous);
			for (const auto target : feature->SetFullscreenDebugSelected(feature == fullscreen)) {
				if (std::ranges::find(changedTargets, target) == changedTargets.end())
					changedTargets.push_back(target);
			}
		}
		engine::RebuildShaderInjectionVariants(changedTargets);
		_fullscreenDebugFeature.store(fullscreen, std::memory_order_release);
		return true;
	}

	settings::Registry FeatureManager::BuildRegistry()
	{
		auto registry = settings::BuildCoreRegistry();
		for (auto* feature : _registeredFeatures) {
			if (feature->AlwaysLoaded())
				continue;
			const auto key = feature->GetConfigKey();
			if (auto* live = feature->GetLiveSettings()) {
				live->section = { "features", key, "settings" };
				live->log = feature->Log();
				live->overrides.Bind(key, live->SceneSchema());
				for (auto* section : live->overrides.Sections())
					feature->AddKeyedSection(*section);
			}
			settings::AddFeatureSections(
				registry, key, feature->GetSettingsSchema(), feature->KeyedSections(),
				feature->SupportsEnableToggle() ? std::optional{ feature->DefaultEnabled() } : std::nullopt);
		}
		return registry;
	}

	void FeatureManager::PrepareAll()
	{
		_lightingSource = nullptr;
		_lightingInputs.clear();
		_loadedFeatures.clear();
		for (auto* feature : _registeredFeatures) {
			if (!std::ranges::contains(feature_config::kAllFeatureKeys, feature->GetConfigKey()))
				L->error("Feature {} is missing from kAllFeatureKeys; it registers last", feature->GetName());
			feature->SetState({});
			feature->_dependencyOnly = false;
			feature->_presetSwitch = Feature::Switch::User;
			feature->_lighting = {};
			feature->_enabled.store(feature->DefaultEnabled(), std::memory_order_release);
		}

		const auto configRoot = feature_config::GetRoot();
		const auto* features = configRoot["features"].as_table();

		const auto failConfiguration = [](Feature* a_feature, std::string a_detail) {
			if (a_detail.empty()) {
				a_detail = "Feature configuration failed";
			}
			a_feature->SetRuntimeState(FeatureRuntimeState::kFailed, a_detail);
			L->error("Feature {} configuration failed: {}", a_feature->GetName(), a_detail);
		};

		for (auto* feature : _registeredFeatures) {
			const auto featureTable = feature->AlwaysLoaded() ? toml::table{} : *features->get(feature->GetConfigKey())->as_table();

			std::string error;
			try {
				if (!feature->Configure(featureTable, error)) {
					failConfiguration(feature, std::move(error));
					continue;
				}
				ConfigureSections(*feature, featureTable);

				feature->_enabled.store(featureTable["enabled"].value_or(feature->BaseEnabled()), std::memory_order_release);

				const auto* deactivation = compat::Find(*feature);
				const bool desiredActive = (feature->AlwaysLoaded() || feature_config::ParseActivation(featureTable)) && !deactivation;
				if (desiredActive && feature->LightingSource())
					_lightingSource = feature;
				if (!deactivation && feature->LightingInput())
					_lightingInputs.push_back(feature);
				feature->SetState({ .desiredActive = desiredActive,
					.runtimeState = desiredActive ? FeatureRuntimeState::kPending : FeatureRuntimeState::kInactive,
					.detail = deactivation ? std::string(deactivation->rule.reason) : std::string{} });
			} catch (...) {
				failConfiguration(feature, util::CurrentExceptionMessage());
			}
		}
		// Shader registrations close before a preset can be selected or reloaded.
		// Keep its dependencies resident, without changing load or enabled in TOML.
		if (_lightingSource) {
			for (auto* feature : _lightingInputs) {
				if (feature->GetState().runtimeState == FeatureRuntimeState::kInactive) {
					feature->_dependencyOnly = true;
					feature->SetState({ .desiredActive = true });
				}
			}
		}
	}

	void FeatureManager::PrepassAll()
	{
		DispatchRuntimeCallbacks(*this, "Prepass", [](Feature& a_feature) { a_feature.Prepass(); });
	}

	void FeatureManager::WriteSharedDataAll(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4)
	{
		// Resolve the preset before its consumers, including on repeated packs.
		if (_lightingSource) {
			auto& lighting = *_lightingSource->LightingSource();
			lighting = {};
			if (_lightingSource->IsHealthy() && _lightingSource->IsEnabled())
				_lightingSource->WriteSharedData(a_feature, a_fo4);
			for (auto* feature : _lightingInputs) {
				if (!feature->IsHealthy())
					continue;
				const auto requested = lighting.*feature->LightingInput();
				const bool before = feature->IsEnabled();
				feature->_lighting = lighting;
				feature->_presetSwitch.store(!requested ? Feature::Switch::User :
											 *requested ? Feature::Switch::On :
														  Feature::Switch::Off,
					std::memory_order_release);
				if (before != feature->IsEnabled())
					feature->OnEnabledChanged(!before);
			}
		}
		for (auto* feature : GetAll()) {
			if (feature != _lightingSource && feature->IsEnabled())
				feature->WriteSharedData(a_feature, a_fo4);
		}
	}

	void FeatureManager::ReportDegraded(Feature& a_feature, std::string a_detail)
	{
		L->warn("Feature {} degraded: {}", a_feature.GetName(), a_detail);
		a_feature.SetRuntimeState(FeatureRuntimeState::kDegraded, std::move(a_detail));
	}

	void FeatureManager::WriteSharedFrameDataAll(render::SharedDataCB& a_shared)
	{
		for (auto* feature : GetAll()) {
			if (feature->IsEnabled())
				feature->WriteSharedFrameData(a_shared);
		}
	}

	void FeatureManager::ActivateAll()
	{
		_loadedFeatures.clear();

		for (auto* feature : _registeredFeatures) {
			const auto& state = feature->GetState();
			if (state.runtimeState == FeatureRuntimeState::kFailed || state.runtimeState == FeatureRuntimeState::kDegraded) {
				continue;
			}
			if (state.runtimeState == FeatureRuntimeState::kInactive) {
				L->info("Feature {} inactive; skipping{}", feature->GetName(), state.detail.empty() ? "" : ": " + state.detail);
				continue;
			}
			const bool wasActive = state.runtimeState == FeatureRuntimeState::kActive;
			if (!state.desiredActive || (!wasActive && state.runtimeState != FeatureRuntimeState::kPending)) {
				continue;
			}

			if (wasActive) {
				_loadedFeatures.push_back(feature);
				continue;
			}

			L->info("Loading feature: {}", feature->GetName());
			try {
				const auto result = feature->Activate();
				feature->ApplyActivationResult(result);
				switch (result.GetOutcome()) {
				case ActivationOutcome::kFailed:
					L->error("Feature {} reported a load failure: {}", feature->GetName(), result.GetDetail());
					break;
				case ActivationOutcome::kActive:
					feature->_loaded = true;
					_loadedFeatures.push_back(feature);
					break;
				case ActivationOutcome::kDegraded:
					L->error("Feature {} reported degraded activation: {}", feature->GetName(), result.GetDetail());
					break;
				}
			} catch (...) {
				const auto reason = util::CurrentExceptionMessage();
				feature->ApplyActivationResult(ActivationResult::Degraded(reason));
				L->error("Feature {} threw during Activate(): {}", feature->GetName(), reason);
			}
		}

		for (auto* feature : _registeredFeatures) {
			const auto& state = feature->GetState();
			try {
				if (state.detail.empty()) {
					L->info(
						"Feature state: {} state={} desired={} enabled={}",
						feature->GetName(),
						FeatureRuntimeStateName(state.runtimeState),
						state.desiredActive,
						feature->IsEnabled());
				} else {
					L->info(
						"Feature state: {} state={} desired={} enabled={} detail={}",
						feature->GetName(),
						FeatureRuntimeStateName(state.runtimeState),
						state.desiredActive,
						feature->IsEnabled(),
						std::string_view(state.detail).substr(0, 256));
				}
			} catch (...) {
			}
		}
	}

	void FeatureManager::OnDataLoadedAll()
	{
		if (!cs::render::RegisterMenuEvents())
			L->warn("UI event source unavailable; menu tracking is disabled.");
		DispatchRuntimeCallbacks(*this, "OnDataLoaded", [](Feature& a_feature) {
			a_feature.OnDataLoaded();
		});
	}

	void FeatureManager::OnBeforeSaveOrLoadAll()
	{
		DispatchRuntimeCallbacks(*this, "OnBeforeSaveOrLoad", [](Feature& a_feature) {
			a_feature.OnBeforeSaveOrLoad();
		});
	}

	void FeatureManager::GameResetAll()
	{
		DispatchRuntimeCallbacks(*this, "GameReset", [](Feature& a_feature) {
			a_feature.GameReset();
		});
	}

	void FeatureManager::OnPostPostLoadAll()
	{
		DispatchRuntimeCallbacks(*this, "OnPostPostLoad", [](Feature& a_feature) {
			a_feature.OnPostPostLoad();
		});
	}

	void FeatureManager::OnD3D11ReadyAll(IDXGIAdapter* a_adapter, ID3D11Device* a_device)
	{
		if (_d3d11ReadyDone) {
			return;
		}
		_d3d11ReadyDone = true;
		DispatchRuntimeCallbacks(*this, "OnD3D11Ready", [a_adapter, a_device](Feature& a_feature) {
			a_feature.OnD3D11Ready(a_adapter, a_device);
		});
	}

	bool ShaderInjectionFeature::ValidateShaderInjections(std::string& a_error)
	{
		_injectionsOperational.Set(InjectionGate::kValidated, false);
		const bool valid = ValidateInjectionPrerequisites(a_error) &&
		                   engine::ValidateShaderInjectionRoutes(GetName(), a_error) &&
		                   PrepareInjectionVariants(a_error);
		{
			std::scoped_lock lock(_injectionErrorMutex);
			_injectionError = valid ? std::string{} : a_error;
		}
		_injectionsOperational.Set(InjectionGate::kValidated, valid);
		return valid;
	}

	std::vector<engine::ShaderInjectionTarget> ShaderInjectionFeature::RefreshShaderOwnership()
	{
		auto unowned = engine::GetUnownedShaderTargets(GetName());
		_injectionsOperational.Set(InjectionGate::kOwned, unowned.empty());
		return unowned;
	}

	std::string ShaderInjectionFeature::GetInjectionValidationError() const
	{
		std::scoped_lock lock(_injectionErrorMutex);
		return _injectionError;
	}

	bool ShaderInjectionFeature::RequireSharedData(std::string& a_error, std::string_view a_consequence)
	{
		if (render::IsSharedDataReady())
			return true;
		a_error = "the shared substrate is unavailable";
		if (!a_consequence.empty()) {
			a_error += ", so ";
			a_error += a_consequence;
		}
		return false;
	}

	void FeatureManager::ValidateShaderInjectionsAll()
	{
		for (auto* feature : _loadedFeatures) {
			if (!feature || !PrepareRuntimeCallback(*feature, "ValidateShaderInjections")) {
				continue;
			}

			std::string reason;
			bool valid = false;
			try {
				valid = feature->ValidateShaderInjections(reason);
			} catch (...) {
				reason = util::CurrentExceptionMessage();
			}
			if (valid) {
				continue;
			}

			if (reason.empty()) {
				reason = "shader injection validation failed";
			}
			L->error(
				"Feature {} failed shader-injection validation: {}",
				feature->GetName(),
				reason);
			feature->SetRuntimeState(FeatureRuntimeState::kFailed, std::move(reason));
		}
		RefreshShaderOwnership();
	}

	void FeatureManager::ApplyShaderOwnership(const feature_config::ShaderOwnershipConfig& a_config)
	{
		render::CheckFrameBoundary("FeatureManager::ApplyShaderOwnership");
		engine::ApplyShaderOwnershipConfig(a_config);
		RefreshShaderOwnership();
	}

	void FeatureManager::RefreshShaderOwnership()
	{
		const bool enabled = engine::IsShaderInjectionEnabled();
		const auto join = [](const std::vector<std::string_view>& a_names) {
			std::string joined;
			for (const auto name : a_names)
				joined += std::format("{}{}", joined.empty() ? "" : ", ", name);
			return joined;
		};
		std::vector<std::string_view> targets;
		std::vector<std::string_view> suspended;
		for (auto* feature : _loadedFeatures) {
			if (!feature)
				continue;
			const auto unowned = feature->RefreshShaderOwnership();
			if (!feature->FollowsShaderOwnership())
				continue;
			// Degraded features suspend and resume too; only active ones are reported.
			feature->SetSuspended(!unowned.empty());
			if (!feature->IsActive())
				continue;
			std::vector<std::string_view> names;
			for (const auto target : unowned) {
				const auto* metadata = engine::GetShaderInjectionTarget(target);
				names.push_back(metadata ? metadata->name : "unknown");
				if (!std::ranges::contains(targets, names.back()))
					targets.push_back(names.back());
			}
			std::string note;
			if (!names.empty()) {
				suspended.push_back(feature->GetName());
				note = enabled ?
				           std::format("Suspended: custom shaders are off for {}", join(names)) :
				           "Suspended: custom shaders are off";
			}
			feature->SetActiveNote(std::move(note));
		}

		std::string summary;
		if (!enabled)
			summary = "Custom shaders are off; shader features are suspended";
		else if (!suspended.empty())
			summary = std::format("Custom shaders are off for {}; suspended features: {}", join(targets), join(suspended));
		if (summary == _ownershipSummary)
			return;
		_ownershipSummary = summary;
		L->info("{}", summary.empty() ? "Custom shaders are on; shader features are active" : summary);
	}
}
