#pragma once

#include "LogThrottle.h"
#include "Menu/DebugViewSelection.h"
#include "Menu/PresetGallery.h"
#include "Menu/SettingsLayout.h"
#include "Menu/Wumbo.h"
#include "Render/ShaderInjectionTargets.h"
#include "Settings/PresetManager.h"

#include <DearModdingUI/Client.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <toml++/toml.hpp>
#include <unordered_map>
#include <vector>

namespace cs
{
	class Feature;

	class Menu
	{
	public:
		static Menu& Get();

		void Load();
		bool Save();
		void ApplyDebugViewSelections();
		void SelectDebugView(const Feature& a_feature, std::string_view a_view);
		void DrawDebugViewSelector(const Feature& a_feature);

		void DrawHome(dmui::Client& a_client);
		void DrawAdvanced(dmui::Client& a_client);
		void DrawPresets(dmui::Client& a_client);
		void DrawChangelog(dmui::Client& a_client);
		void ObserveHostFrame(dmui::Client& a_client);
		void OnHostDeviceReady() noexcept;

		void RequestClearShaderCache();
		// UI thread. a_submit runs once the player confirms; its text is an error.
		void RequestConfirm(std::string a_title, std::string a_body, std::string a_accept, dmui::DialogSession::Submit a_submit);
		void ReleaseImages() noexcept;

		static void ToggleCustomShaders();
		static void ToggleShaderTargets(std::string a_label, std::vector<engine::ShaderInjectionTarget> a_targets);
		// Arms the stepping keys; never saved.
		static inline std::atomic_bool blocksShaders{ false };
		static void StepBlockedShader(bool a_next);
		// Opens a path in the shell; a failure shows a toast.
		static void OpenPath(const std::filesystem::path& a_path, DMUI_ExternalTargetKind a_kind);
		static void ShowToast(
			std::string a_text,
			double a_durationSec = 3.0,
			DMUI_StatusSeverity a_severity = DMUI_STATUS_SEVERITY_INFO,
			std::string a_title = {});

	private:
		Menu();

		class StartupLoadSnapshot
		{
		public:
			void Capture(const toml::table& a_root);
			[[nodiscard]] bool RequiresRestart(std::string_view a_key, bool a_requested) const;

		private:
			std::unordered_map<std::string, bool> _loads;
		};

		enum class ImageImportFailure : std::uint8_t
		{
			kNone,
			kTransient,
			kPermanent
		};

		[[nodiscard]] static bool ShouldImportImage(
			bool a_hasHandle,
			ImageImportFailure a_previousFailure,
			bool a_sourceChanged,
			bool a_querySucceeded,
			bool a_imageReady,
			bool a_retryDue) noexcept;

		struct ConfirmRequest
		{
			std::string title;
			std::string body;
			std::string accept;
			dmui::DialogSession::Submit submit;
		};

		struct DebugImage
		{
			ID3D11ShaderResourceView* source{};
			std::uint32_t width{};
			std::uint32_t height{};
			std::uint64_t generation{};
			std::uint64_t retryAfterFrame{};
			ImageImportFailure importFailure{
				ImageImportFailure::kNone
			};
			log::ChangeLatch<DMUI_Result> loggedFailure;
			dmui::ImageResource image;
		};

		void SetDebugViewSelection(const Feature& a_feature, std::string_view a_view);
		void DrawWhatsNew(dmui::Client& a_client);
		void DrawShaderFiles(dmui::Client& a_client);
		void DrawCompatibility(dmui::Client& a_client);
		void DrawFeatureOverview(dmui::Client& a_client);
		void DrawLinks(dmui::Client& a_client);
		void DrawFaq(dmui::Client& a_client);
		void DrawBulletList(dmui::Client& a_client, const std::vector<std::string>& a_items);
		void DrawShaderSettings(dmui::Client& a_client);
		void DrawShaderBlocking();
		void DrawPresetStack();
		void DrawPresetChoice(dmui::Client& a_client);
		void DrawPresetDetails(dmui::Client& a_client);
		void DrawPresetExport(dmui::Client& a_client);
		static void DrawPresetPictureChoices(PresetExport& a_form);
		static void RunPresetChange(std::string a_done, std::function<bool(PresetManager&, std::string&)> a_run);
		static void EnablePreset(const std::string& a_identity);
		void DrawDebugTexture(dmui::Client& a_client, const Feature& a_feature);
		void StartDialog(
			dmui::Client& a_client,
			const DMUI_DialogDescriptor& a_descriptor,
			dmui::DialogSession::Submit a_submit);
		// Posted to the frame boundary; failures surface as a toast.
		static void ClearShaderCache();
		bool DrawRestartRequired(dmui::Client& a_client, std::string_view a_operation);
		// False only when the host failed the table; a closed section is true.
		bool DrawSectionTable(
			dmui::Client& a_client,
			const ui::SectionTable& a_table,
			const std::function<bool()>& a_draw);
		bool CheckHostResult(
			dmui::Client& a_client,
			bool a_succeeded,
			std::string_view a_operation);

		debug_view::SelectionState _debugViews;
		StartupLoadSnapshot _startupLoads;
		bool _wumbo{};
		ui::WumboState _wumboState;
		std::unordered_map<std::string, DebugImage> _debugImages;
		std::unordered_map<std::string, log::ChangeLatch<DMUI_Result>> _hostCallFailures;
		dmui::DialogSession _dialog;
		std::string _selectedPreset;
		std::string _presetSearch;
		// Lowercase; empty shows every tag.
		std::string _presetTag;
		PresetGallery _presetGallery;
		// Just enabled; the page asks whether its values replace the player's.
		std::string _presetToResolve;
		std::optional<PresetExport> _presetExport;
		std::optional<ConfirmRequest> _confirmRequest;
		std::uint64_t _hostFrameSerial{};
		std::uint64_t _debugImageGeneration{};
	};
}
