#pragma once

#include "Host/FeatureWindow.h"
#include "Host/HostPageCatalog.h"
#include "Host/ShaderCompileOverlay.h"
#include "Host/WorldView.h"
#include "LogThrottle.h"

#include <DearModdingUI/Client.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ID3D11Device;
struct IDXGISwapChain;

namespace cs
{
	class Feature;
}

namespace cs::ui
{
	class EditSession;
}

namespace cs::host
{
	class HostClient
	{
	public:
		static HostClient& Get();

		HostClient(const HostClient&) = delete;
		HostClient& operator=(const HostClient&) = delete;

		void DiscoverAndRegister() noexcept;
		void OnD3D11Bootstrap(
			ID3D11Device* a_device,
			IDXGISwapChain* a_swapChain,
			HWND a_window) noexcept;

		[[nodiscard]] dmui::Client& Client() noexcept { return _client; }

		void PostNotification(
			DMUI_StatusSeverity a_severity,
			std::string a_message,
			std::uint32_t a_durationMilliseconds,
			std::string a_title = {}) noexcept;
		// Discards the player's placement of a_feature's window.
		void ResetWindow(const Feature& a_feature) noexcept;
		void SelectPage(HostPageKind a_kind) noexcept;
		// Inside another feature's page; a failure stops a_feature alone.
		void DrawFeatureEditor(Feature& a_feature, const std::optional<WorldView>& a_view, ui::EditSession& a_edits);
		// Saves one on/off setting; a_key must outlive the frame.
		static void PostSwitch(Feature& a_feature, std::string_view a_key, bool a_on);

	private:
		HostClient();

		enum class FrameDemandAction : std::uint8_t
		{
			kNone,
			kRequest,
			kRelease
		};

		class FrameDemandTracker
		{
		public:
			[[nodiscard]] FrameDemandAction Next(bool a_wanted) const noexcept;
			void Complete(FrameDemandAction a_action, bool a_succeeded) noexcept;
			[[nodiscard]] bool Requested() const noexcept { return _requested; }

		private:
			bool _requested{};
		};

		struct Page
		{
			HostPageDescriptor descriptor;
			Feature* feature{};
			DMUI_PageHandle handle{ DMUI_INVALID_PAGE_HANDLE };
		};

		struct OverlayChannel
		{
			Page* page{};
			FrameDemandTracker demand;
			log::ChangeLatch<DMUI_Result> configurationFailure;
			log::ChangeLatch<DMUI_Result> demandFailure;
		};

		struct WindowChannel
		{
			Feature* feature;
			const FeatureWindow* window;
			OverlayChannel overlay{};
			bool shown{};
			bool focused{};
			log::ChangeLatch<DMUI_Result> focusFailure{};
		};

		struct HotkeyChannel
		{
			const char* name{};
			std::optional<DMUI_HotkeyActionHandle> handle;
			log::ChangeLatch<std::string> binding;
			log::ChangeLatch<DMUI_Result> enableFailure;
			// Last state the host accepted; the host is called only on change.
			std::optional<bool> appliedEnabled;
			std::function<bool()> enabled;
		};

		bool RegisterPages();
		bool RegisterActionsAndObservers();
		void RegisterHotkeys();
		void RegisterHotkey(
			const char* a_name,
			const char* a_id,
			const char* a_displayName,
			const char* a_suggestedChord,
			std::function<void(bool)> a_callback,
			std::function<bool()> a_enabled,
			DMUI_HotkeyContextPolicy a_contextPolicy = DMUI_HOTKEY_CONTEXT_HOST_INPUT_INACTIVE);
		void PublishInitialStatus() noexcept;
		void DrawPage(Page& a_page);
		void DrawProfilingPage(Feature* a_overlay);
		void DrawFeaturePage(Feature& a_feature);
		void DrawWindow(const WindowChannel& a_channel);
		void DrawShaderCompileOverlayPage();
		void DrawFeatureStatusOverlayPage();
		static void DrawFeatureOverlay(Feature& a_feature, const std::function<void()>& a_draw);
		[[nodiscard]] static bool ShowsStatusOverlay(const Feature& a_feature) noexcept;
		void ObserveFrame() noexcept;
		void PostStartupNotices() noexcept;
		static void FlushEdits(Feature& a_feature) noexcept;
		// a_owner drew the closed page; an editor inside it flushes first.
		void FlushPage(Feature* a_owner) noexcept;
		void ObservePageActivity(const dmui::PageActivity& a_activity) noexcept;
		void SyncWindows() noexcept;
		void SyncWindowInput(WindowChannel& a_channel) noexcept;
		void SyncShaderCompileOverlay() noexcept;
		void SyncFeatureStatusOverlay() noexcept;
		void SyncOverlay(
			OverlayChannel& a_overlay,
			std::string_view a_name,
			bool a_wanted,
			const DMUI_ManagedOverlayOptions& a_options) noexcept;
		void ObserveHotkeyBindings() noexcept;
		void ObserveHotkeyBinding(
			HotkeyChannel& a_channel) noexcept;
		void SetHotkeyEnabled(HotkeyChannel& a_channel) noexcept;
		void RetrySwapChain() noexcept;
		void LogFailure(std::string_view a_operation) const noexcept;
		void LogFailureOnce(
			std::string_view a_operation,
			log::ChangeLatch<DMUI_Result>& a_failure) const noexcept;

		dmui::Client _client;
		std::vector<std::unique_ptr<Page>> _pages;
		// Drew an editor since the last page change; its edits need a flush.
		Feature* _editorFeature{};
		// Hotkey callbacks hold references into both.
		std::deque<WindowChannel> _windows;
		std::deque<HotkeyChannel> _hotkeys;
		OverlayChannel _shaderCompileOverlay;
		OverlayChannel _featureStatusOverlay;
		ShaderCompileOverlay _shaderCompile;
		log::ChangeLatch<DMUI_Result> _videoMemoryFailure;
		std::uint32_t _bindingPollCountdown{};
		// A page or window that takes input drew since the last frame observer.
		bool _pageDrawn{};
		std::atomic_bool _registrationComplete{};
		std::atomic_bool _readySeen{};
		std::atomic_bool _unavailableLogged{};
		std::mutex _swapChainMutex;
		IDXGISwapChain* _pendingSwapChain{};
	};
}
