#include "CSEditor.h"

#include "Host/HostClient.h"
#include "Menu/SettingsEdit.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameState.h"
#include "Render/HookRegistry.h"
#include "WeatherTransition.h"
#include "World/EditorIDs.h"
#include "World/GameTime.h"
#include "World/SceneResolver.h"
#include "World/Sky.h"
#include "World/WeatherControl.h"

#include "RE/S/Sky.h"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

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

		// Null, with the reason drawn, unless the weather panels can read it.
		RE::Sky* DrawFullSky()
		{
			auto* sky = RE::Sky::GetSingleton();
			if (engine::IsFullSky())
				return sky;
			ui::Text(sky ? "Sky not in full mode" : "Sky not available", { .tone = ui::Tone::kError });
			return nullptr;
		}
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
		// The page draws inside Main::Swap, on the same thread.
		render::RegisterPostSwap(*this, [this] {
			_edits.SaveUndrawn();
			_timePause.Update(_overrides.TakePeriodEdited());
		});
		static bool updateInstalled = false;
		if (!engine::EnsureDetourInstalled<Sky_UpdateWeather>(updateInstalled, RE::ID::Sky::UpdateWeather, "Sky::UpdateWeather"))
			FailLoad("CS Editor weather transition hook failed to install.");
		if (!_window.Install())
			FailLoad("CS Editor window failed to register its frame callback.");
	}

	void CSEditor::OnDataLoaded()
	{
		engine::InstallGameTimeMenuGuard();
	}

	void CSEditor::Prepass()
	{
		engine::MaintainWeatherLock();
	}

	std::string CSEditor::Page::Key() const
	{
		return feature ? feature->GetConfigKey() : records ? "Records" :
		                                                     "";
	}

	CSEditor::Page CSEditor::PickPage()
	{
		using Option = ui::Option<Page>;
		std::vector<Option> options{ { {}, "Weather and Scenes" }, { { .records = true }, "Records" } };
		for (auto* feature : FeatureManager::Get().GetAll()) {
			if (const auto title = feature->GetEditorTitle(); !title.empty())
				options.push_back({ { feature }, std::string(title) });
		}
		if (!std::exchange(_pageRestored, true)) {
			const auto saved = feature_config::GetRoot().at_path("menu.cs_editor.page").value_or(std::string{});
			if (const auto option = std::ranges::find(options, saved, [](const Option& a_option) { return a_option.value.Key(); }); option != options.end())
				_page = option->value;
		}
		if (!std::ranges::contains(options, _page, &Option::value))
			_page = {};
		if (ui::PickChoice<Page>({ "cs-editor-page", { .label = "Editor" } }, _page, options))
			ui::EditSession::Report(feature_config::UpdateOwnedSettings(cs_editor::kPagePath, settings::SerializeFull(cs_editor::kPageSchema, { _page.Key() })));
		return _page;
	}

	void CSEditor::DrawTimeAndWeather()
	{
		if (render::GetFrameState().mainOrLoading)
			return;
		const ui::Section section{ "cs-editor-now", { .title = "Time and Weather" } };
		if (!section)
			return;
		_weather.DrawGameTime();
		if (engine::IsFullSky())
			_weather.DrawWeather(*RE::Sky::GetSingleton());
	}

	void CSEditor::DrawSettings()
	{
		_window.DrawButtons();
		// FO4: another thread presents loading screens; edits need the main one.
		const bool editable = !render::IsAnyMenuOpen({ render::TrackedMenu::kLoading });
		const auto page = PickPage();
		DrawTimeAndWeather();
		if (page.feature || page.records) {
			if (editable && page.feature)
				host::HostClient::Get().DrawFeatureEditor(*page.feature, _window.GetWorldView(), _edits);
			else if (editable)
				_records.Draw(_edits);
			return;
		}

		if (const ui::Section section{ "cs-editor-time", { .title = "Time" } }; section) {
			_weather.DrawTimeSpeed();
			_weather.DrawDevelopmentConditions();
		}

		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "cs-editor-transitions", { .title = "Transitions" } }; section) {
			field(&cs_editor::Settings::weatherTransitionScale, { .format = "%.2fx", .logarithmic = true });
			field(&cs_editor::Settings::periodTransitionHours, { .format = "%.2f h" });
			field(&cs_editor::Settings::locationTransitionSeconds, { .format = "%.1f s" });
			field(&cs_editor::Settings::transitionEase, { .format = "%.2f" });
		}

		if (const ui::Section section{ "cs-editor-window", { .title = "Windows" } }; section) {
			field(&cs_editor::Settings::showWeatherWindow, { .label = "Show Weather Window" });
			field(&cs_editor::Settings::editorSize, { .format = "%.2fx" });
		}

		auto* sky = DrawFullSky();
		if (sky) {
			if (const ui::Section section{ "cs-editor-status", { .title = "Weather Status" } }; section)
				_weather.DrawStatus(*sky);
			if (const ui::Section section{ "cs-editor-controls", { .title = "Weather Controls" } }; section)
				_weather.DrawControls(*sky);
			if (const ui::Section section{ "cs-editor-information", { .title = "Weather Information" } }; section)
				_weather.DrawInformation(*sky);
		}
		if (editable)
			_overrides.Draw(sky ? _weather.GetTargetWeather(*sky) : nullptr, GetSettings().locationTransitionSeconds, _edits);
	}

	const host::FeatureWindow* CSEditor::GetWindow()
	{
		static const auto window = _window.Describe([this] { DrawSettings(); });
		return &window;
	}

	std::span<const host::FeatureHotkey> CSEditor::GetHotkeys()
	{
		static const std::array hotkeys{
			host::FeatureHotkey{ "dearmodding.cs.cs-editor.weather-window.toggle", "Toggle Weather Window", "Shift+F10",
				[this] { host::HostClient::PostSwitch(*this, "showWeatherWindow", !GetSettings().showWeatherWindow); } }
		};
		return hotkeys;
	}

	bool CSEditor::IsOverlayActive() const
	{
		return GetSettings().showWeatherWindow && !render::GetFrameState().mainOrLoading;
	}

	void CSEditor::DrawOverlay()
	{
		if (auto* sky = DrawFullSky()) {
			_weather.DrawStatus(*sky);
			_weather.DrawCurrentInformation(*sky);
		}
	}

	namespace
	{
		cs::AutoRegister<CSEditor> _autoRegister;
	}
}
