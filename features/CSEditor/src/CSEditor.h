#pragma once

#include "CSEditorSettings.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "SceneOverrideEditor.h"
#include "WeatherPanel.h"

namespace cs::features
{
	namespace cs_editor
	{
		// Any thread. True while the CS Editor page is drawn.
		bool IsOpen() noexcept;
	}

	// Upstream CS Editor's weather picker, time and override tools.
	class CSEditor final : public Feature
	{
	public:
		static CSEditor* GetSingleton();

		std::string_view GetName() const override { return "CSEditor"; }
		std::string_view GetDisplayName() const override { return "CS Editor"; }
		std::string GetFeatureSummary() const override { return "Weather picker, time controls and feature overrides by weather, time and place."; }
		bool SupportsEnableToggle() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kUtility; }

		void Load() override;
		void OnDataLoaded() override;
		void Prepass() override;
		void DrawSettings() override;
		void DrawOverlay() override;
		bool IsOverlayActive() const override;

		const cs_editor::Settings& GetSettings() const { return _live.Get(); }

	private:
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		static void ApplyTransitions();
		// The feature whose page is picked; null for the controls drawn here.
		Feature* PickEditor();

		settings::LiveSettings<cs_editor::kSchema> _live{ { .finalize = [](const cs_editor::Settings&) { ApplyTransitions(); }, .notComparable = { "showWeatherWindow" } } };
		cs_editor::WeatherPanel _weather;
		cs_editor::SceneOverrideEditor _overrides;
		Feature* _editor = nullptr;
	};
}
