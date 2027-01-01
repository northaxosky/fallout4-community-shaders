#pragma once

#include "DebugView.h"
#include "FeatureCategories.h"
#include "FeatureState.h"
#include "Render/PresetLighting.h"
#include "Render/ShaderDefineProvider.h"
#include "Settings/LiveSettings.h"
#include "Settings/SettingsMetadata.h"
#include "Utils/CSUtil.h"
#include "Utils/UndoHistory.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <spdlog/spdlog.h>
#include <toml++/toml.hpp>

struct IDXGIAdapter;
struct ID3D11Device;
namespace cs::render
{
	struct SharedFeatureDataCB;
	struct FO4SharedDataCB;
	struct SharedDataCB;
}

namespace cs
{
	namespace settings
	{
		class SettingsEdit;
	}

	namespace feature_config
	{
		struct ShaderOwnershipConfig;
	}

	namespace host
	{
		struct FeatureHotkey;
		struct FeatureWindow;
		struct WorldView;
	}

	namespace ui
	{
		class EditSession;
	}

	namespace telemetry
	{
		class Sink;
	}

	class Feature : public engine::ShaderDefineProvider
	{
	public:
		virtual ~Feature() = default;

		virtual std::string_view GetName() const = 0;
		virtual std::string_view GetDisplayName() const { return GetName(); }
		virtual std::string GetConfigKey() const { return std::string(GetName()); }
		spdlog::logger* Log() const;
		virtual bool IsInstalled() const;

		FeatureState GetState() const
		{
			std::scoped_lock lock(_stateMutex);
			return { _desiredActive, _runtimeState.load(std::memory_order_acquire), _stateDetail };
		}
		bool IsActive() const noexcept
		{
			const auto state = _runtimeState.load(std::memory_order_acquire);
			return state == FeatureRuntimeState::kActive || state == FeatureRuntimeState::kDegraded;
		}
		bool IsHealthy() const noexcept { return _runtimeState.load(std::memory_order_acquire) == FeatureRuntimeState::kActive; }
		bool IsLoaded() const noexcept override { return _loaded; }
		Feature* GetRuntimeOwner() const noexcept override { return const_cast<Feature*>(this); }

		// Framework-owned live switch; opt-outs are always switched on.
		virtual bool SupportsEnableToggle() const { return true; }
		virtual bool DefaultEnabled() const { return true; }
		// The enabled presets' switch, else the default.
		bool BaseEnabled() const { return _baseEnabled.value_or(DefaultEnabled()); }
		// Has no settings section; only a compatibility rule can turn it off.
		virtual bool AlwaysLoaded() const { return false; }
		FeatureSwitch GetSwitchState() const noexcept
		{
			return { _presetSwitch.load(std::memory_order_acquire), _dependencyOnly, IsSuspended() };
		}
		bool IsEnabled() const noexcept
		{
			const auto state = GetSwitchState();
			return state.Effective(IsSwitchedOn());
		}
		// The user's switch alone, for UI and persistence.
		bool IsSwitchedOn() const noexcept
		{
			return !SupportsEnableToggle() || _enabled.load(std::memory_order_acquire);
		}
		bool IsSuspended() const noexcept { return _suspended.load(std::memory_order_acquire); }

		// Configure must remain side-effect-free.
		virtual bool Configure(const toml::table& a_table, std::string& a_error)
		{
			auto* live = GetLiveSettings();
			return !live || live->Configure(a_table, a_error);
		}
		virtual void Load() {}
		virtual ActivationResult Activate();
		virtual void OnDataLoaded() {}
		// Main thread, before the game saves or loads.
		virtual void OnBeforeSaveOrLoad() {}
		// Main thread, before a save loads or a new game starts.
		virtual void GameReset() {}
		virtual void Prepass() {}
		virtual void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB&) {}
		using LightingSwitch = std::optional<bool> render::PresetLighting::*;
		virtual render::PresetLighting* LightingSource() noexcept { return nullptr; }
		virtual LightingSwitch LightingInput() const noexcept { return nullptr; }
		// Only the effective switch crosses threads. Parameters belong to the render thread.
		const render::PresetLighting& Lighting() const noexcept { return _lighting; }
		bool IsPresetOnly() const noexcept { return _dependencyOnly; }
		// Fills the b5 frame block the host built; the b6 and b8 writers cannot reach it.
		virtual void WriteSharedFrameData(render::SharedDataCB&) {}
		virtual void OnRuntimeQuarantined(std::string_view, std::string_view) noexcept {}
		// Fires after IsEnabled() flips; resources outlive the flip.
		virtual void OnEnabledChanged(bool) noexcept {}

		// Defer wrappers until every feature loads.
		virtual void OnPostPostLoad() {}

		// Failed loads skip the feature.
		void FailLoad(std::string a_reason) noexcept
		{
			_loadFailed = true;
			_loadFailureReason = std::move(a_reason);
		}

		virtual void DrawSettings() {}
		// Settings transaction; null without schema fields.
		virtual settings::LiveSettingsAccess* GetLiveSettings() { return nullptr; }
		settings::LiveSettingsAccess* GetLiveSettings() const { return const_cast<Feature*>(this)->GetLiveSettings(); }
		// Sections under `[features.X]` whose entries are keyed by a form or place.
		std::span<settings::KeyedSection* const> KeyedSections() const noexcept { return _keyedSections; }
		// Before FeatureManager::BuildRegistry; a_section stays bound for good.
		void AddKeyedSection(settings::KeyedSection& a_section) { _keyedSections.push_back(&a_section); }
		settings::SchemaView GetSettingsSchema() const
		{
			auto* live = GetLiveSettings();
			return live ? live->Schema() : settings::SchemaView{};
		}
		// Takes part in presets, A/B comparison and Remote Control.
		bool SharesLiveSettings() const
		{
			auto* live = GetLiveSettings();
			return live ? live->shared : SupportsEnableToggle();
		}
		// Restart-only fields whose next-launch value differs.
		std::vector<std::string_view> RestartPending() const
		{
			auto* live = GetLiveSettings();
			return live ? live->RestartPending() : std::vector<std::string_view>{};
		}

		virtual bool ProducesTelemetry() const { return false; }
		// Telemetry must read only cached or atomic state.
		virtual void CollectTelemetry(telemetry::Sink&) const {}

		// Feature-specific diagnostics drawn in the host's Debug section.
		virtual bool HasDebugUI() const { return false; }
		virtual void DrawDebug() {}

		// A page in the CS Editor; an empty title adds none.
		virtual std::string_view GetEditorTitle() const { return {}; }
		// a_view holds the game picture while a window draws the page.
		// a_edits saves what the page changes.
		virtual void DrawEditor(const std::optional<host::WorldView>&, ui::EditSession&) {}

		// Pinned values Remote Control can set; the Debug section draws them.
		virtual std::span<FeatureDebugOverride> GetDebugOverrides() noexcept { return {}; }

		virtual std::span<const FeatureDebugView> GetDebugViews() const noexcept { return {}; }
		// Selected GetDebugViews() index plus one; zero while none is selected.
		std::uint32_t GetDebugView() const noexcept { return _debugView.load(std::memory_order_acquire); }
		// Runs after every host selection, with the view it replaced.
		virtual void OnDebugViewSelected(std::uint32_t) noexcept {}
		// Render thread only; the texture is borrowed until the next render callback.
		virtual FullscreenDebugData GetFullscreenDebugData() const noexcept { return {}; }

		// Resets non-settings state before the defaults commit.
		virtual void RestoreDefaultSettings() {}

		bool HasResettableSettings() const { return SupportsEnableToggle() || GetLiveSettings(); }
		bool HasModifiedSettings() const
		{
			auto* live = GetLiveSettings();
			return (live && live->Modified()) || (SupportsEnableToggle() && IsSwitchedOn() != BaseEnabled());
		}

		// Overlays render even while settings are closed.
		virtual void DrawOverlay() {}

		// True while DrawOverlay needs frames.
		virtual bool IsOverlayActive() const { return false; }

		// A window apart from the shared overlay; read once at registration.
		virtual const host::FeatureWindow* GetWindow() { return nullptr; }
		// Besides the window's own; read once at registration.
		virtual std::span<const host::FeatureHotkey> GetHotkeys() { return {}; }

		// Warning toast posted once when the host UI is ready; empty posts none.
		virtual std::string GetStartupNotice() const { return {}; }

		// Fires after D3D11 device creation.
		virtual void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) {}

		// Fires once after shader injections freeze, before the first frame.
		virtual bool ValidateShaderInjections(std::string&) { return true; }
		// Re-derives ownership-dependent state; returns the targets now unowned.
		virtual std::vector<engine::ShaderInjectionTarget> RefreshShaderOwnership() { return {}; }
		// True suspends the whole feature while a registered target is unowned.
		virtual bool FollowsShaderOwnership() const { return false; }

		virtual std::string GetFeatureSummary() const { return {}; }

		virtual std::string GetCategory() const { return FeatureCategories::kOther; }

		virtual bool IsInMenu() const { return true; }

		// False hides the feature's own page; its settings live on another page.
		virtual bool IsInFeatureList() const { return true; }

		// Show load failures instead of silently skipping.
		virtual void DrawFailLoadMessage() {}

	private:
		friend class FeatureManager;
		void SetState(FeatureState a_state)
		{
			std::scoped_lock lock(_stateMutex);
			_desiredActive = a_state.desiredActive;
			_stateDetail = std::move(a_state.detail);
			_runtimeState.store(a_state.runtimeState, std::memory_order_release);
		}
		void SetRuntimeState(FeatureRuntimeState a_state, std::string a_detail = {})
		{
			std::scoped_lock lock(_stateMutex);
			_stateDetail = std::move(a_detail);
			_runtimeState.store(a_state, std::memory_order_release);
		}
		void ApplyActivationResult(const ActivationResult& a_result)
		{
			auto state = GetState();
			state.ApplyActivationResult(a_result);
			SetState(std::move(state));
		}
		// Notify on effective changes. Preset overrides also notify when the manager packs lighting.
		void SetInput(std::atomic_bool& a_input, bool a_value) noexcept;
		void SetSuspended(bool a_suspended) noexcept;
		// Active features carry no detail, so it can hold a neutral note.
		void SetActiveNote(std::string a_note)
		{
			std::scoped_lock lock(_stateMutex);
			if (_runtimeState.load(std::memory_order_acquire) == FeatureRuntimeState::kActive)
				_stateDetail = std::move(a_note);
		}
		bool BeginRuntimeQuarantine() noexcept
		{
			auto expected = FeatureRuntimeState::kActive;
			return _runtimeState.compare_exchange_strong(expected, FeatureRuntimeState::kDegraded, std::memory_order_acq_rel);
		}
		void ResetLoadFailure() noexcept
		{
			_loadFailed = false;
			_loadFailureReason.clear();
		}
		bool HasLoadFailed() const noexcept { return _loadFailed; }
		const std::string& LoadFailureReason() const noexcept { return _loadFailureReason; }

		mutable std::mutex _stateMutex;
		bool _desiredActive = false;
		std::string _stateDetail;
		std::atomic<FeatureRuntimeState> _runtimeState{ FeatureRuntimeState::kPending };
		mutable spdlog::logger* _log = nullptr;
		bool _loadFailed = false;
		bool _loaded = false;
		std::atomic_bool _enabled{ true };
		std::optional<bool> _baseEnabled;
		std::vector<settings::KeyedSection*> _keyedSections;
		using Switch = FeatureSwitch::Mode;
		std::atomic<Switch> _presetSwitch{ Switch::User };
		bool _dependencyOnly = false;
		render::PresetLighting _lighting{};
		std::atomic_bool _suspended{ false };
		std::atomic_uint32_t _debugView{ 0 };
		std::string _loadFailureReason;
	};

	// Operational = validated and owned; only ShaderInjectionFeature writes it.
	class InjectionGate
	{
	public:
		bool load(std::memory_order a_order = std::memory_order_acquire) const noexcept
		{
			return _bits.load(a_order) == (kValidated | kOwned);
		}

	private:
		friend class ShaderInjectionFeature;
		static constexpr std::uint8_t kValidated = 1;
		static constexpr std::uint8_t kOwned = 2;
		void Set(std::uint8_t a_bit, bool a_on) noexcept
		{
			if (a_on)
				_bits.fetch_or(a_bit, std::memory_order_acq_rel);
			else
				_bits.fetch_and(static_cast<std::uint8_t>(~a_bit), std::memory_order_acq_rel);
		}
		std::atomic<std::uint8_t> _bits{ 0 };
	};

	// Owns the operational flags and the common injection validation.
	class ShaderInjectionFeature : public Feature
	{
	public:
		// Prerequisites, routes, variants; validated if all pass.
		bool ValidateShaderInjections(std::string& a_error) final;
		bool IsInjectionOperational() const noexcept { return _injectionsOperational.load(std::memory_order_acquire); }
		std::string GetInjectionValidationError() const;
		std::vector<engine::ShaderInjectionTarget> RefreshShaderOwnership() final;
		// Presentation features override this to false; only their injections stop.
		bool FollowsShaderOwnership() const override { return true; }

	protected:
		// Runs before route validation; the feature's own readiness checks.
		virtual bool ValidateInjectionPrerequisites(std::string&) { return true; }
		// Runs after route validation, once the routes exist.
		virtual bool PrepareInjectionVariants(std::string&) { return true; }
		static bool RequireSharedData(std::string& a_error, std::string_view a_consequence = {});

		// Permanently drops the feature's injections, e.g. after a quarantine.
		void RevokeInjections() noexcept { _injectionsOperational.Set(InjectionGate::kValidated, false); }

		InjectionGate _injectionsOperational;

	private:
		mutable std::mutex _injectionErrorMutex;
		std::string _injectionError;
	};

	template <const engine::ShaderDefineDeclaration& Declaration>
	class ShaderFeature : public ShaderInjectionFeature
	{
	public:
		std::string_view GetShaderDefineName() const override { return Declaration.GetShaderDefineName(); }
		engine::ShaderDefineOptions GetShaderDefineOptions(engine::ShaderInjectionTarget a_target = engine::ShaderInjectionTarget::kCount) const override { return Declaration.GetShaderDefineOptions(a_target, IsFullscreenDebugSelected()); }
		bool HasShaderDefine(engine::ShaderInjectionTarget a_target) const override { return Declaration.HasShaderDefine(a_target); }
		bool RequiresShaderGraphicsPair(engine::ShaderInjectionTarget a_target) const override { return Declaration.RequiresShaderGraphicsPair(a_target); }
		engine::ShaderStageMask GetShaderDefineStages(engine::ShaderInjectionTarget a_target) const override { return Declaration.GetShaderDefineStages(a_target); }
		const engine::ShaderDefineProvider* GetShaderDefineDeclaration() const noexcept override { return &Declaration; }
	};

#ifdef TRACY_SUPPORT
	namespace detail
	{
		inline std::string FeatureZoneName(const Feature* a_feature, std::string_view a_method)
		{
			const auto featureName = a_feature->GetName();
			std::string name;
			name.reserve(featureName.size() + a_method.size() + 1);
			name.append(featureName.data(), featureName.size());
			name.push_back(':');
			name.append(a_method.data(), a_method.size());
			return name;
		}
	}
#endif

	class FeatureManager
	{
	public:
		static FeatureManager& Get();

		void Register(Feature* a_feature);

		// Binds each feature's stored sections and describes them to the store.
		settings::Registry BuildRegistry();
		void PrepareAll();
		void ActivateAll();
		void OnDataLoadedAll();
		void OnBeforeSaveOrLoadAll();
		void GameResetAll();
		void OnPostPostLoadAll();
		void PrepassAll();

		// Health gate only; disabled features still get callbacks.
		// Callback failures quarantine features without unloading them.
		bool PrepareRuntimeCallback(Feature& a_feature, std::string_view a_phase) noexcept;
		bool PrepareMenuCallback(Feature& a_feature, std::string_view a_phase) noexcept;
		void QuarantineRuntimeCallback(
			Feature& a_feature,
			std::string_view a_phase,
			std::string_view a_reason) noexcept;

		// Health-gates a_fn and quarantines the feature if it throws.
		template <class Fn>
		void RunRuntimeCallback(Feature& a_feature, std::string_view a_phase, Fn&& a_fn) noexcept
		{
			if (!PrepareRuntimeCallback(a_feature, a_phase))
				return;
			try {
				a_fn();
			} catch (...) {
				QuarantineRuntimeCallback(a_feature, a_phase, util::CurrentExceptionMessage());
			}
		}

		// Quarantines the feature on a throw, then rethrows to the caller.
		template <class Fn, class OnFailure = void (*)(const std::string&)>
		decltype(auto) QuarantineOnThrow(
			Feature& a_feature,
			std::string_view a_phase,
			Fn&& a_fn,
			OnFailure&& a_onFailure = [](const std::string&) {})
		{
			try {
				return a_fn();
			} catch (...) {
				const auto reason = util::CurrentExceptionMessage();
				QuarantineRuntimeCallback(a_feature, a_phase, reason);
				a_onFailure(reason);
				throw;
			}
		}

		// Live settings plus 'enabled'; null outside presets and A/B.
		std::optional<toml::table> SnapshotLiveSettings(const Feature& a_feature, bool a_forComparison = false) const;
		// Frame boundary only; shared features refuse during A/B.
		std::optional<settings::PreparedLiveSettings> PrepareLiveSettings(
			Feature& a_feature,
			const toml::table& a_values,
			settings::Scope a_scope,
			settings::Persist a_persist,
			std::string_view a_phase,
			std::string& a_error,
			const settings::ComparisonKey* a_key = nullptr);
		// Sets the enabled presets' values; LoadAllSettings makes them live.
		void SetBase(const toml::table& a_base);
		// Prepares and applies one feature's commit at the frame boundary.
		// A kNow commit is one undo step unless a_undoable is false.
		bool CommitLiveSettings(
			Feature& a_feature,
			const toml::table& a_values,
			settings::Scope a_scope,
			settings::Persist a_persist,
			std::string_view a_phase,
			std::string& a_error,
			bool a_undoable = true);
		// Resets non-settings state, then commits every default and saves.
		bool RestoreDefaults(Feature& a_feature, std::string& a_error);
		// UI thread: posts the page's edits as one commit.
		void CommitEdits(Feature& a_feature, bool a_pageExit);
		// Keeps the feature loaded but marks part of it unavailable.
		void ReportDegraded(Feature& a_feature, std::string a_detail);
		bool SaveAllSettings(std::string& a_error);
		bool LoadAllSettings(std::string& a_error);
		bool ResetAllSettings(std::string& a_error);

		// Main thread only; a preset change or a load clears it.
		util::UndoHistory& History() noexcept { return _history; }
		// Runs a_change as one undo step of the features' stored tables.
		void RecordChange(std::string a_label, std::vector<Feature*> a_features, const std::function<void()>& a_change);
		void RecordChange(Feature& a_feature, const std::function<void()>& a_change);

		// Notify each feature on first D3D11 device creation.
		void OnD3D11ReadyAll(IDXGIAdapter* a_adapter, ID3D11Device* a_device);

		// Runs after the injection freeze so features can reject a partial delivery path.
		void ValidateShaderInjectionsAll();

		// Sole route for ownership changes; refreshes every feature.
		void ApplyShaderOwnership(const feature_config::ShaderOwnershipConfig& a_config);

		void WriteSharedDataAll(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4);
		void WriteSharedFrameDataAll(render::SharedDataCB& a_shared);

		auto GetAll() const noexcept
		{
			return _loadedFeatures | std::views::filter([](Feature* a_feature) noexcept {
				return a_feature && a_feature->IsHealthy();
			});
		}
		const std::vector<Feature*>& GetRegisteredFeatures() const noexcept { return _registeredFeatures; }
		[[nodiscard]] Feature* Find(std::string_view a_name) const noexcept;
		bool ApplyDebugViews(std::span<const FeatureDebugSelection> a_selections);
		Feature* GetFullscreenDebugFeature() const noexcept
		{
			return _fullscreenDebugFeature.load(std::memory_order_acquire);
		}

	private:
		FeatureManager() = default;
		void RefreshShaderOwnership();
		bool SaveFeature(Feature& a_feature);
		// Values from `[features.X]`; absent keys mean the base value.
		std::optional<settings::PreparedLiveSettings> PrepareStored(
			Feature& a_feature,
			const toml::table& a_stored,
			std::string_view a_phase,
			std::string& a_error);
		std::expected<void, std::string> RestoreStored(Feature& a_feature, const toml::table& a_stored);
		std::vector<Feature*> _registeredFeatures;
		std::vector<Feature*> _loadedFeatures;
		Feature* _lightingSource = nullptr;
		std::vector<Feature*> _lightingInputs;
		std::atomic<Feature*> _fullscreenDebugFeature{ nullptr };
		bool _d3d11ReadyDone = false;
		std::string _ownershipSummary;
		util::UndoHistory _history;
	};

	// A static instance registers T; kAllFeatureKeys order is lifecycle order.
	template <class T>
	struct AutoRegister
	{
		AutoRegister() { FeatureManager::Get().Register(T::GetSingleton()); }
	};
}

#ifdef TRACY_SUPPORT
#	define CS_DETAIL_CONCAT_INNER(a, b) a##b
#	define CS_DETAIL_CONCAT(a, b) CS_DETAIL_CONCAT_INNER(a, b)
#	define CS_FEATURE_ZONE_IMPL(featurePtr, methodLiteral, id)                                                             \
		const auto CS_DETAIL_CONCAT(csFeatureZoneName_, id) = ::cs::detail::FeatureZoneName((featurePtr), (methodLiteral)); \
		ZoneTransientN(CS_DETAIL_CONCAT(csFeatureZone_, id), CS_DETAIL_CONCAT(csFeatureZoneName_, id).c_str(), true)
#	define CS_FEATURE_ZONE(featurePtr, methodLiteral) CS_FEATURE_ZONE_IMPL(featurePtr, methodLiteral, __COUNTER__)
#else
#	define CS_FEATURE_ZONE(featurePtr, methodLiteral) ((void)0)
#endif
