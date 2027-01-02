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
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ID3D11Device;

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
		void OnD3D11Bootstrap(ID3D11Device* a_device, HWND a_window) noexcept;

		[[nodiscard]] dmui::Client& Client() noexcept { return _client; }

		void PostNotification(
			dmui::Severity a_severity,
			std::string a_message,
			float a_durationSeconds,
			std::string a_title = {}) noexcept;
		// Opens the menu on the page that holds a_feature's settings.
		void SelectPage(const Feature& a_feature) noexcept;
		void SelectPage(HostPageKind a_kind) noexcept;
		// The player's key, empty when unbound; the suggested one without a host.
		[[nodiscard]] std::string HotkeyChord(const FeatureHotkey& a_hotkey) const;
		// Draw or action callback only; closing the window returns to the menu.
		void OpenWindow(const Feature& a_feature);
		// Discards the player's placement of a_feature's window.
		void ResetWindow(const Feature& a_feature) noexcept;
		// Inside another feature's page; a failure stops a_feature alone.
		void DrawFeatureEditor(Feature& a_feature, const std::optional<WorldView>& a_view, ui::EditSession& a_edits);
		// Saves one on/off setting; a_key must outlive the frame.
		static void PostSwitch(Feature& a_feature, std::string_view a_key, bool a_on);
		// One undo or redo at the frame boundary; a toast names the change.
		static void StepHistory(bool a_undo);

	private:
		HostClient();

		// Named for the menu's search only; the pages draw their own rows.
		struct SearchState
		{};
		using SearchFields = dmui::Fields<SearchState>;
		static std::unique_ptr<const SearchFields> DescribeSettings(const Feature& a_feature);

		struct Page
		{
			HostPageDescriptor descriptor;
			Feature* feature{};
			dmui::Page handle;
			std::unique_ptr<const SearchFields> searchFields;
		};

		struct OverlayChannel
		{
			Page* page{};
			bool demanded{};
			log::ChangeLatch<DMUI_Result> failure;
		};

		struct WindowChannel
		{
			Feature* feature;
			const FeatureWindow* window;
			OverlayChannel overlay{};
			bool shown{};
			bool focused{};
			// The menu page it was opened from.
			const Page* returnTo{};
			log::ChangeLatch<DMUI_Result> focusFailure{};
		};

		struct ActionChannel
		{
			std::string id;
			// For the log.
			std::string name;
			dmui::Action action;
			// Empty for an action that is always enabled.
			std::function<bool()> enabled{};
			bool bindable{};
			log::ChangeLatch<std::string> binding{};
			log::ChangeLatch<DMUI_Result> enableFailure{};
			// Last state the host accepted; the host is called only on change.
			std::optional<bool> appliedEnabled{};
		};
		using ActionPress = std::function<void(const dmui::ActionEvent&)>;

		bool RegisterPages();
		bool RegisterObservers();
		void RegisterActions();
		void RegisterAction(dmui::ActionInfo a_info, ActionPress a_press, std::function<bool()> a_enabled = {});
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
			const dmui::OverlayOptions& a_options) noexcept;
		void ObserveBinding(ActionChannel& a_channel) noexcept;
		void SetEnabled(ActionChannel& a_channel) noexcept;

		dmui::Client _client;
		std::vector<std::unique_ptr<Page>> _pages;
		// The last menu page drawn.
		const Page* _menuPage{};
		// Drew an editor since the last page change; its edits need a flush.
		Feature* _editorFeature{};
		// Callbacks hold references into it.
		std::deque<WindowChannel> _windows;
		std::vector<ActionChannel> _actions;
		OverlayChannel _shaderCompileOverlay;
		OverlayChannel _featureStatusOverlay;
		ShaderCompileOverlay _shaderCompile;
		std::uint32_t _bindingPollCountdown{};
		// A page or window that takes input drew since the last frame observer.
		bool _pageDrawn{};
		// The same for the frame before; key actions run between the two.
		bool _pageShown{};
		bool _menuOpen{};
		std::atomic_bool _registrationComplete{};
	};
}
