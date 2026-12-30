#include "CSEditor.h"

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/HookRegistry.h"
#include "WeatherTransition.h"
#include "World/EditorIDs.h"
#include "World/GameTime.h"
#include "World/SceneResolver.h"
#include "World/Weather.h"
#include "World/WeatherControl.h"

#include "RE/S/Sky.h"

#include <DearModdingUI/UI.h>
#include <DearModdingUI/UI/Colors.h>

namespace cs::features
{
	namespace
	{
		struct Sky_UpdateWeather
		{
			static void thunk(RE::Sky* a_sky)
			{
				const auto& settings = CSEditor::GetSingleton()->GetSettings();
				cs_editor::weather_transition::BeforeUpdate(*a_sky, settings);
				func(a_sky);
				cs_editor::weather_transition::AfterUpdate(*a_sky, settings);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	CSEditor* CSEditor::GetSingleton()
	{
		static CSEditor instance;
		return &instance;
	}

	void CSEditor::ApplyTransitions()
	{
		const auto& settings = GetSingleton()->GetSettings();
		scene::SetTransitions({ settings.periodTransitionHours, settings.locationTransitionSeconds, settings.transitionEase });
	}

	void CSEditor::Load()
	{
		ApplyTransitions();
		// Editor IDs are recorded as forms load, so the cache must precede game data.
		engine::InstallEditorIDCache();
		engine::InstallWeatherLockHooks();
		static bool updateInstalled = false;
		if (!engine::EnsureDetourInstalled<Sky_UpdateWeather>(updateInstalled, RE::ID::Sky::UpdateWeather, "Sky::UpdateWeather"))
			FailLoad("CS Editor weather transition hook failed to install.");
	}

	void CSEditor::OnDataLoaded()
	{
		engine::InstallGameTimeMenuGuard();
	}

	void CSEditor::Prepass()
	{
		engine::MaintainWeatherLock();
	}

	void CSEditor::DrawSettings()
	{
		const auto showError = [](const char* a_message) {
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "%s", a_message);
		};

		if (const ui::Section section{ "cs-editor-time", "Time" }; section) {
			_weather.DrawTimeControls();
			_weather.DrawDevelopmentConditions();
		}

		if (const ui::Section section{ "cs-editor-transitions", "Transitions" }; section) {
			settings::SettingsEdit edit{ *this };
			const auto field = edit.Bind(_live);
			field(&cs_editor::Settings::weatherTransitionScale, { .format = "%.2fx", .flags = dmui::ui::SliderFlags::kLogarithmic });
			field(&cs_editor::Settings::periodTransitionHours, { .format = "%.2f h" });
			field(&cs_editor::Settings::locationTransitionSeconds, { .format = "%.1f s" });
			field(&cs_editor::Settings::transitionEase, { .format = "%.2f" });
		}

		auto* sky = RE::Sky::GetSingleton();
		if (!sky || sky->mode.get() != RE::Sky::Mode::kFull) {
			showError(sky ? "Sky not in full mode" : "Sky not available");
			_overrides.Draw(nullptr);
			return;
		}
		if (engine::GetAllWeathers().empty())
			engine::LoadWeatherList();

		if (const ui::Section section{ "cs-editor-status", "Weather Status" }; section)
			_weather.DrawStatus(*sky);
		if (const ui::Section section{ "cs-editor-controls", "Weather Controls" }; section)
			_weather.DrawControls(*sky);
		if (const ui::Section section{ "cs-editor-information", "Weather Information" }; section)
			_weather.DrawInformation(*sky);
		_overrides.Draw(_weather.GetTargetWeather(*sky));
	}

	namespace
	{
		cs::AutoRegister<CSEditor> _autoRegister;
	}
}
