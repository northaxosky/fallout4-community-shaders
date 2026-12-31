#include "WeatherPanel.h"

#include "Feature.h"
#include "Menu/SettingWidgets.h"
#include "RecordPicker.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"
#include "World/CelestialTransition.h"
#include "World/EditorIDs.h"
#include "World/FormKey.h"
#include "World/GameTime.h"
#include "World/Weather.h"
#include "World/WeatherControl.h"

#include "RE/B/BGSShaderParticleGeometryData.h"
#include "RE/C/Console.h"
#include "RE/P/PlayerCharacter.h"
#include "RE/P/ProcessLists.h"
#include "RE/S/Setting.h"
#include "RE/S/Sky.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <functional>
#include <numbers>
#include <string_view>

namespace cs::features::cs_editor
{
	namespace
	{
		using Data = RE::TESWeather::WeatherData;
		using Flag = RE::TESWeather::WeatherDataFlags;

		constexpr std::uint32_t kAllWeatherFlags = 0x7F;
		constexpr std::uint32_t kUnclassifiedFlag = 0x40;
		constexpr std::uint32_t kTrackedFlags = 0x3F;
		constexpr float kGameHourMax = 23.99f;
		constexpr float kTimeScaleMin = 0.1f;
		constexpr float kTimeScaleMax = 4000.0f;

		struct FlagInfo
		{
			Flag flag;
			const char* name;
			// Packed; zero is the theme's success color.
			std::uint32_t color;
		};

		// FO4: Snow bit marks dust/radstorms, aurora bits radstorms; highest first.
		constexpr std::array<FlagInfo, 6> kFlags{
			FlagInfo{ Flag::kRainy, "Rainy", ui::Pack({ 0.4f, 0.7f, 1.0f }) },
			FlagInfo{ Flag::kPermAurora, "Radstorm", ui::Pack({ 0.5f, 1.0f, 0.3f }) },
			FlagInfo{ Flag::kAuroraFollowsSun, "Radstorm Sun", ui::Pack({ 0.7f, 1.0f, 0.5f }) },
			FlagInfo{ Flag::kSnow, "Dusty", ui::Pack({ 0.85f, 0.7f, 0.45f }) },
			FlagInfo{ Flag::kCloudy, "Cloudy", ui::Pack({ 0.7f, 0.7f, 0.7f }) },
			FlagInfo{ Flag::kPleasant, "Pleasant", 0 }
		};

		constexpr std::array<Flag, 6> kFilterOrder{
			Flag::kPleasant, Flag::kCloudy, Flag::kRainy, Flag::kSnow, Flag::kPermAurora, Flag::kAuroraFollowsSun
		};

		std::uint32_t Flags(const RE::TESWeather& a_weather)
		{
			return engine::GetWeatherByte(a_weather, Data::kFlags);
		}

		const FlagInfo& Info(Flag a_flag)
		{
			return *std::ranges::find(kFlags, a_flag, &FlagInfo::flag);
		}

		std::uint32_t WeatherColor(const RE::TESWeather& a_weather)
		{
			const auto theme = ui::Theme();
			const auto flags = Flags(a_weather);
			for (const auto& entry : kFlags) {
				if (flags & static_cast<std::uint32_t>(entry.flag))
					return entry.color ? entry.color : theme.success;
			}
			return flags == 0 ? theme.warning : theme.info;
		}

		std::string FlagNames(const RE::TESWeather& a_weather)
		{
			const auto flags = Flags(a_weather);
			if ((flags & kTrackedFlags) == 0)
				return "None";
			std::string names;
			for (const auto flag : kFilterOrder) {
				if (flags & static_cast<std::uint32_t>(flag)) {
					if (!names.empty())
						names += ", ";
					names += Info(flag).name;
				}
			}
			return names;
		}

		std::string FormatWeather(const RE::TESWeather* a_weather)
		{
			if (!a_weather)
				return "None";
			return std::format("{} [{}]", engine::DescribeForm(a_weather), FlagNames(*a_weather));
		}

		void Bullet(const char* a_format, auto... a_args)
		{
			ui::Text(std::vformat(a_format, std::make_format_args(a_args...)), { .wrap = true, .bullet = true });
		}

		void DisplayBasicInfo(const RE::TESWeather* a_weather, float a_pct)
		{
			if (!a_weather) {
				Bullet("No Weather Found");
				return;
			}
			const auto name = FormatWeather(a_weather);
			const std::array spans{ ui::MakeSpan(0, name.size(), { .color = WeatherColor(*a_weather) }) };
			ui::Text(name, { .wrap = true, .bullet = true, .spans = spans });
			if (const ui::Tooltip tooltip{}; tooltip) {
				const auto editorID = engine::GetEditorID(a_weather);
				ui::Text(std::format("Editor ID: {}\nForm ID: 0x{:08X}\nFlags: {}",
					editorID.empty() ? "None" : std::string(editorID), a_weather->GetFormID(), FlagNames(*a_weather)));
			}
			if (a_pct >= 0.0f)
				Bullet("Weather Percentage: {:.1f}%", a_pct * 100.0f);
		}

		void DisplayPrecipitationInfo(const RE::TESWeather* a_weather)
		{
			if (!a_weather || !a_weather->precipitationData) {
				Bullet("Particle Density: No precipitation data");
				return;
			}
			constexpr auto kParticleDensity = RE::BGSShaderParticleGeometryData::kParticleDensity;
			const auto& settings = a_weather->precipitationData->data;
			if (settings.size() > kParticleDensity)
				Bullet("Particle Density: {:.3f}", settings[kParticleDensity].f);
			const auto* texture = a_weather->precipitationData->particleTexture.textureName.c_str();
			Bullet("Particle Texture: {}", texture && *texture ? texture : "None");
			const auto begin = engine::GetWeatherByte(*a_weather, Data::kBeginPrecip);
			const auto end = engine::GetWeatherByte(*a_weather, Data::kEndPrecip);
			Bullet("Precip Begin Fade-In: {:.3f} (raw {})", begin / 255.0f, begin);
			Bullet("Precip End Fade-Out: {:.3f} (raw {})", end / 255.0f, end);
			ui::TooltipText("When precipitation starts and stops in a transition.");
		}

		void DisplayLightningInfo(const RE::TESWeather* a_weather)
		{
			if (!a_weather || engine::GetWeatherByte(*a_weather, Data::kThunderFreq) == 0)
				return;
			const util::Rgb color{ engine::GetWeatherByte(*a_weather, Data::kLightningR), engine::GetWeatherByte(*a_weather, Data::kLightningG), engine::GetWeatherByte(*a_weather, Data::kLightningB) };
			Bullet("Lightning Color: {}", util::FormatHexColor(color));
			Bullet("Thunder Frequency: {}", engine::GetWeatherByte(*a_weather, Data::kThunderFreq));
			ui::TooltipText("Lower is more often.");
			const auto begin = engine::GetWeatherByte(*a_weather, Data::kBeginThunder);
			const auto end = engine::GetWeatherByte(*a_weather, Data::kEndThunder);
			Bullet("Lightning Begin Fade-In: {:.3f} (raw {})", begin / 255.0f, begin);
			Bullet("Lightning End Fade-Out: {:.3f} (raw {})", end / 255.0f, end);
		}

		void DisplayWindInfo(const RE::TESWeather* a_weather, const RE::Sky& a_sky)
		{
			const auto speed = a_weather ? engine::GetWeatherByte(*a_weather, Data::kWindSpeed) : 0;
			if (!a_weather || (speed == 0 && a_sky.windSpeed <= 0.0f))
				return;
			Bullet("Weather Wind Speed: {:.2f} (raw {})", speed / 255.0f, speed);
			ui::TooltipText("The wind this weather sets.");
			Bullet("Sky Wind Speed: {:.2f}", a_sky.windSpeed);
			ui::TooltipText("The wind right now.");
			const auto direction = engine::GetWeatherByte(*a_weather, Data::kWindDir);
			const auto range = engine::GetWeatherByte(*a_weather, Data::kWindDirRange);
			Bullet("Wind Direction: {:.1f}\xc2\xb0 (raw {})", direction * (360.0f / 256.0f), direction);
			Bullet("Wind Direction Range: {:.1f}\xc2\xb0 (raw {})", range * (180.0f / 256.0f), range);
			// FO4: wind-vs-player needs Skyrim's 30.5 degree offset; heading only.
			if (const auto* player = RE::PlayerCharacter::GetSingleton()) {
				auto heading = std::fmod(player->data.angle.z * (180.0f / std::numbers::pi_v<float>), 360.0f);
				if (heading < 0.0f)
					heading += 360.0f;
				Bullet("Player Direction: {:.1f}\xc2\xb0", heading);
			}
		}

		void DisplayWeatherInfo(const RE::TESWeather* a_weather, float a_pct, const RE::Sky& a_sky)
		{
			DisplayBasicInfo(a_weather, a_pct);
			DisplayPrecipitationInfo(a_weather);
			DisplayLightningInfo(a_weather);
			DisplayWindInfo(a_weather, a_sky);
		}

		bool HasCustomSettings(const RE::TESWeather* a_weather)
		{
			const auto key = engine::FormKey(a_weather);
			return !key.empty() && std::ranges::any_of(FeatureManager::Get().GetAll(), [&](Feature* a_feature) {
				const auto* live = a_feature->GetLiveSettings();
				return live && live->overrides.IsEnabled(scene::Layer::kWeather, key);
			});
		}
	}

	namespace
	{
		void ApplyDevelopmentConditions(WeatherLock& a_lock, TimePause& a_time)
		{
			if (render::GetFrameState().mainOrLoading)
				return;
			RE::Console::ExecuteCommand("player.setav speedmult 500");
			// ToggleAI flips this flag, so a second press must not run it.
			if (const auto* actors = RE::ProcessLists::GetSingleton(); actors && actors->runSchedules)
				RE::Console::ExecuteCommand("tai");
			if (auto* vanity = RE::GetINISetting("bDisableAutoVanityMode:Camera"))
				vanity->SetBinary(true);
			engine::PauseGameTime();
			a_time.Claim();
			engine::SetGameHour(12.0f);
			engine::RequestTimeJumpTransition();
			constexpr std::uint32_t kCommonwealthClear = 0x2B52A;
			if (const auto* sky = RE::Sky::GetSingleton(); sky && sky->mode.get() == RE::Sky::Mode::kFull)
				a_lock.LockForPlayer(RE::TESForm::GetFormByID<RE::TESWeather>(kCommonwealthClear));
		}
	}

	void WeatherPanel::DrawDevelopmentConditions()
	{
		constexpr const char* kHelp =
			"A calm test scene: fast movement, AI off, noon with time stopped, clear weather, no idle camera. "
			"Saves keep the speed and the stopped time. To undo, use speedmult 100, timescale 20 and tai in the console.";
		if (ui::DrawButtonField({ "cs-editor-development", { .label = "Development Conditions", .help = kHelp } }, "Apply", !render::GetFrameState().mainOrLoading))
			render::PostToFrame([this] { ApplyDevelopmentConditions(_lock, _time); });
	}

	void WeatherPanel::DrawGameTime()
	{
		const auto hour = engine::GetGameHour();
		if (!hour)
			return;
		const bool paused = engine::IsGameTimePaused();
		ui::DrawActionField({ "cs-editor-game-time", { .label = "Game Time", .help = "Adjust the current game time" } }, [&] {
			const ui::Layout row{ "time", { ui::Fit(), ui::Fill() } };
			if (!row)
				return;
			row.Next();
			if (ui::Button({ .label = paused ? "Resume Time" : "Pause Time", .id = "pause", .tooltip = "Pause or resume game time progression" })) {
				if (paused)
					engine::ResumeGameTime();
				else
					engine::PauseGameTime();
				_time.Claim();
			}
			row.Next();
			float gameHour = *hour;
			const auto edit = ui::Numeric("hour", gameHour, { .min = 0, .max = kGameHourMax, .format = "%.2f" });
			if (edit.changed) {
				engine::SetGameHour(gameHour);
				// A drag refreshes the sky at most every 0.1 s
				const auto now = std::chrono::steady_clock::now();
				if (now - _lastScrubRefresh >= std::chrono::milliseconds{ 100 }) {
					engine::RequestTimeJumpTransition();
					_lastScrubRefresh = now;
				}
			}
			// The release always refreshes, so the final hour never gets skipped
			if (edit.completed)
				engine::RequestTimeJumpTransition();
		});
	}

	void WeatherPanel::DrawTimeSpeed()
	{
		const auto scale = engine::GetTimeScale();
		if (!scale)
			return;
		const bool paused = engine::IsGameTimePaused();
		// Sync slider with actual value.
		if (paused)
			_timeScaleSlider = std::max(*scale, kTimeScaleMin);
		else if (std::abs(*scale - _timeScaleSlider) > 0.01f)
			_timeScaleSlider = *scale;
		const auto help = std::format("Adjust how fast time passes (vanilla: {:.1f}x)", engine::kVanillaTimeScale);
		ui::DrawActionField({ "cs-editor-time-speed", { .label = "Time Speed", .help = help } }, [&] {
			const ui::Layout row{ "speed", { ui::Fit(), ui::Fill(), ui::Fit() } };
			if (!row)
				return;
			row.Next();
			if (ui::Button({ .label = "Reset Speed", .tooltip = std::format("Reset time speed to vanilla ({:.1f}x)", engine::kVanillaTimeScale) })) {
				engine::ResetTimeScale();
				_timeScaleSlider = engine::kVanillaTimeScale;
			}
			row.Next();
			{
				const ui::Disabled disabled{ paused };
				if (ui::Numeric("scale", _timeScaleSlider, { .min = kTimeScaleMin, .max = kTimeScaleMax, .format = "%.1f", .logarithmic = true }))
					engine::SetTimeScale(_timeScaleSlider);
			}
			row.Next();
			ui::Text(*scale == engine::kVanillaTimeScale ? "Vanilla Speed" : std::format("{:.1f}x", *scale));
		});
	}

	void WeatherPanel::DrawStatus(RE::Sky& a_sky)
	{
		auto* current = a_sky.currentWeather;
		if (!current) {
			ui::Text("No Active Weather", { .tone = ui::Tone::kWarning });
			return;
		}
		if (HasCustomSettings(current))
			ui::Text("Has Custom Settings", { .tone = ui::Tone::kSuccess });
		else
			ui::Text("Using Default Settings", { .tone = ui::Tone::kDisabled });
		ui::DrawTextField({ "cs-editor-weather-current", { .label = "Current Weather" } }, engine::DescribeForm(current));

		const float pct = std::clamp(a_sky.currentWeatherPct, 0.0f, 1.0f);
		const bool transitioning = a_sky.lastWeather && pct < 1.0f;
		// Always reserve space for transition info to prevent UI shifting.
		ui::DrawTextField({ "cs-editor-weather-last", { .label = "Transitioning From" } }, transitioning ? engine::DescribeForm(a_sky.lastWeather) : "No Transition");
		const auto overlay = transitioning ? std::format("Transition: {:.1f}%", pct * 100.0f) : std::string{};
		ui::ProgressBar(transitioning ? pct : 0.0f, { .overlayText = overlay });
	}

	void WeatherPanel::DrawControls(RE::Sky& a_sky)
	{
		ui::DrawActionField({ "cs-editor-weather-filter", { .label = "Filter by Weather Type", .help = "Limits the Weather list at the top." } }, [&] {
			if (const ui::Layout row{ "all", { ui::Fit(), ui::Fit() } }; row) {
				row.Next();
				if (ui::Button({ .label = "Select All" }))
					_flagFilter = kAllWeatherFlags;
				row.Next();
				if (ui::Button({ .label = "Clear All" }))
					_flagFilter = 0;
			}
			std::array<DMUI_LayoutCell, kFilterOrder.size() + 1> cells;
			cells.fill(ui::Fit());
			const ui::Layout types{ "types", cells };
			if (!types)
				return;
			const auto filter = [&](const char* a_name, std::uint32_t a_bit) {
				types.Next();
				bool checked = (_flagFilter & a_bit) != 0;
				if (ui::Toggle(a_name, checked, { .label = a_name }))
					_flagFilter ^= a_bit;
			};
			for (const auto flag : kFilterOrder)
				filter(Info(flag).name, static_cast<std::uint32_t>(flag));
			filter("None", kUnclassifiedFlag);
			ui::TooltipText("Weathers without any of these types.");
		});

		ui::PickToggle({ "cs-editor-weather-instant", { .label = "Accelerate Weather Change", .help = "Changes weather at once." } }, _instantChange);
		if (ui::DrawButtonField({ "cs-editor-weather-reset", { .label = "Reset Weather", .help = "Unlocks the weather and returns to the climate's own." } }, "Reset")) {
			engine::ResetWeather();
			// Update the selection to reflect the reset weather without double-applying.
			_selected = a_sky.defaultWeather;
		}
	}

	void WeatherPanel::DrawWeather(RE::Sky& a_sky)
	{
		ui::DrawActionField({ "cs-editor-weather", { .label = "Weather", .help = "Changes the weather. The lock keeps it until you unlock it." } }, [&] {
			const ui::Layout row{ "weather", { ui::Fit(), ui::Fill() } };
			if (!row)
				return;
			row.Next();
			DrawLock(a_sky);
			row.Next();
			DrawPicker(a_sky);
		});
	}

	void WeatherPanel::DrawLock(RE::Sky& a_sky)
	{
		const bool locked = _lock.IsPlayerLock();
		const char* tooltip = !engine::AreWeatherLockHooksInstalled() ? "The lock works, but the weather may flash briefly." :
		                      locked                                  ? "Lets the weather change again." :
		                                                                "Keeps this weather.";
		if (!ui::Button({ .label = locked ? "Unlock Weather" : "Lock Weather", .id = "lock", .tooltip = tooltip, .style = locked ? ui::ButtonStyle::kPrimary : ui::ButtonStyle::kDefault }))
			return;
		if (locked)
			_lock.ReleasePlayerLock();
		else
			_lock.LockForPlayer(a_sky.currentWeather);
	}

	void WeatherPanel::DrawPicker(const RE::Sky& a_sky)
	{
		const auto shown = [this](const RE::TESForm* a_form) {
			const auto flags = Flags(static_cast<const RE::TESWeather&>(*a_form));
			// Unclassified includes weathers with no flags or only untracked flags.
			return _flagFilter == kAllWeatherFlags ||
			       (flags & _flagFilter & kTrackedFlags) != 0 ||
			       ((_flagFilter & kUnclassifiedFlag) && (flags & kTrackedFlags) == 0);
		};
		const auto picked = PickRecord("cs-editor-weather", GetTargetWeather(a_sky),
			{ .records = [&] {
				 auto weathers = engine::GetRecords(RE::TESWeather::FORM_ID);
				 std::erase_if(weathers, std::not_fn(shown));
				 return weathers; },
				.placeholder = "Select Weather",
				.label = [](const RE::TESForm& a_form) { return FormatWeather(static_cast<const RE::TESWeather*>(&a_form)); },
				.color = [](const RE::TESForm& a_form) { return WeatherColor(static_cast<const RE::TESWeather&>(a_form)); } });
		if (picked) {
			_selected = static_cast<RE::TESWeather*>(*picked);
			engine::ApplyWeather(_selected, _instantChange);
		}
	}

	void WeatherPanel::DrawInformation(RE::Sky& a_sky)
	{
		// Keep the last weather once the engine clears it.
		if (a_sky.lastWeather)
			_cachedLastWeather = a_sky.lastWeather;
		auto* last = a_sky.lastWeather ? a_sky.lastWeather : _cachedLastWeather;
		const ui::Table table{ "cs-editor-weather-comparison", { .columns = { { .label = "Current Weather" }, { .label = "Last Weather" } } } };
		if (!table)
			return;
		table.Next();
		DisplayWeatherInfo(a_sky.currentWeather, a_sky.currentWeatherPct, a_sky);
		table.Next();
		DisplayWeatherInfo(last, std::abs(a_sky.currentWeatherPct - 1.0f), a_sky);
	}

	void WeatherPanel::DrawCurrentInformation(const RE::Sky& a_sky)
	{
		DisplayWeatherInfo(a_sky.currentWeather, a_sky.currentWeatherPct, a_sky);
	}

	RE::TESWeather* WeatherPanel::GetTargetWeather(const RE::Sky& a_sky) const
	{
		return _selected ? _selected : a_sky.currentWeather;
	}
}
