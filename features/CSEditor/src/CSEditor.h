#pragma once

#include "CSEditorSettings.h"
#include "EditorWindow.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "Menu/EditSession.h"
#include "RecordEditor.h"
#include "SceneOverrideEditor.h"
#include "WeatherPanel.h"

namespace cs::features
{
	// Upstream CS Editor's weather picker, time and override tools.
	class CSEditor final : public Feature
	{
	public:
		static CSEditor* GetSingleton();

		std::string_view GetName() const override { return "CSEditor"; }
		std::string_view GetDisplayName() const override { return "CS Editor"; }
		std::string GetFeatureSummary() const override { return "Edit weather, time, lighting and lights while you play."; }
		bool SupportsEnableToggle() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kUtility; }

		void Load() override;
		void OnDataLoaded() override;
		void Prepass() override;
		void DrawSettings() override;
		void DrawOverlay() override;
		bool IsOverlayActive() const override;
		const host::FeatureWindow* GetWindow() override;
		void OnRuntimeQuarantined(std::string_view, std::string_view) noexcept override { _window.Close(); }
		std::span<const host::FeatureHotkey> GetHotkeys() override;
		void OnBeforeSaveOrLoad() override
		{
			_window.LeaveCamera();
			// The save would keep the stopped clock; the next frame stops it again.
			_timePause.Release();
		}

		const cs_editor::Settings& GetSettings() const { return _live.Get(); }

	private:
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		static void ApplyTransitions();
		// One of the pages drawn here, or another feature's.
		struct Page
		{
			Feature* feature = nullptr;
			bool records = false;

			bool operator==(const Page&) const = default;
			// Names the page in the settings file.
			std::string Key() const;
		};
		Page PickPage();
		void DrawTimeAndWeather();

		settings::LiveSettings<cs_editor::kSchema> _live{ { .finalize = [](const cs_editor::Settings&) { ApplyTransitions(); }, .notComparable = { "showWeatherWindow", "editorSize" } } };
		cs_editor::WeatherLock _weatherLock;
		cs_editor::TimePause _timePause;
		cs_editor::EditorWindow _window{ _weatherLock, _timePause };
		cs_editor::WeatherPanel _weather{ _weatherLock, _timePause };
		ui::EditSession _edits;
		cs_editor::RecordEditor _records;
		cs_editor::SceneOverrideEditor _overrides;
		Page _page;
		bool _pageRestored = false;
	};
}
