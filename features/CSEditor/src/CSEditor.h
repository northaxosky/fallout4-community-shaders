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
	namespace cs_editor
	{
		// Any thread. True while the CS Editor page or window is drawn.
		bool IsOpen() noexcept;
	}

	// Upstream CS Editor's weather picker, time and override tools.
	class CSEditor final : public Feature
	{
	public:
		static CSEditor* GetSingleton();

		std::string_view GetName() const override { return "CSEditor"; }
		std::string_view GetDisplayName() const override { return "CS Editor"; }
		std::string GetFeatureSummary() const override { return "Weather picker, time controls, record edits and feature overrides by weather, time and place."; }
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
		// Main thread, before the game saves or loads.
		void OnBeforeSaveOrLoad() { _window.LeaveCamera(); }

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
		};
		Page PickPage();

		settings::LiveSettings<cs_editor::kSchema> _live{ { .finalize = [](const cs_editor::Settings&) { ApplyTransitions(); }, .notComparable = { "showWeatherWindow" } } };
		cs_editor::EditorWindow _window;
		cs_editor::WeatherPanel _weather;
		ui::EditSession _edits;
		cs_editor::RecordEditor _records;
		cs_editor::SceneOverrideEditor _overrides;
		Page _page;
	};
}
