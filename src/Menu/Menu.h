#pragma once

#include "LogThrottle.h"
#include "Menu/DebugViewSelection.h"
#include "Menu/PresetGallery.h"
#include "Menu/Wumbo.h"
#include "Render/ShaderInjectionTargets.h"
#include "Settings/PresetManager.h"

#include <DearModdingUI/Client.h>
#include <DearModdingUI/TextInput.h>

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

		void DrawHome();
		void DrawAdvanced();
		void DrawPresets();
		void DrawChangelog();
		void ObserveHostFrame();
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
			float a_seconds = 3.0f,
			dmui::Severity a_severity = dmui::Severity::kInfo,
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

		struct ConfirmRequest
		{
			std::string title;
			std::string body;
			std::string accept;
			dmui::DialogSession::Submit submit;
		};

		struct DebugImage
		{
			struct Source
			{
				ID3D11ShaderResourceView* view{};
				std::uint32_t width{};
				std::uint32_t height{};
				std::uint64_t generation{};

				bool operator==(const Source&) const noexcept = default;
			};

			Source source;
			dmui::Image image;
			std::uint64_t retryAfterFrame{};
			log::ChangeLatch<DMUI_Result> loggedFailure;
		};

		void SetDebugViewSelection(const Feature& a_feature, std::string_view a_view);
		void DrawStartupLoading();
		void DrawRestarts();
		void DrawWhatsNew();
		void DrawShaderBlocking();
		void DrawPresetStack();
		void DrawPresetChoice();
		void DrawPresetDetails();
		void DrawPresetExport();
		static void DrawEnabledPresets();
		static void DrawPresetPictureChoices(PresetExport& a_form);
		static void RunPresetChange(std::string a_done, std::function<bool(PresetManager&, std::string&)> a_run);
		static void EnablePreset(const std::string& a_identity);
		void DrawDebugTexture(const Feature& a_feature);
		static void LogImageFailure(std::string_view a_feature, std::string_view a_view, DebugImage& a_image);
		// An exception from a_submit shows in the dialog as its error.
		void StartDialog(const dmui::DialogInfo& a_info, dmui::DialogSession::Submit a_submit);
		// Posted to the frame boundary; failures surface as a toast.
		static void ClearShaderCache();

		debug_view::SelectionState _debugViews;
		StartupLoadSnapshot _startupLoads;
		bool _wumbo{};
		ui::WumboState _wumboState;
		std::unordered_map<std::string, DebugImage> _debugImages;
		dmui::DialogSession _dialog;
		std::string _selectedPreset;
		dmui::TextInputValue _presetSearch;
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
