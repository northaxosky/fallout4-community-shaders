#include "SceneOverrideEditor.h"

#include "Feature.h"
#include "Menu/Menu.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "World/FormKey.h"
#include "World/Location.h"
#include "World/Weather.h"

#include <DearModdingUI/UI.h>
#include <DearModdingUI/UI/Colors.h>

#include "RE/T/TESForm.h"

#include <algorithm>
#include <format>
#include <variant>

namespace cs::features::cs_editor
{
	namespace
	{
		template <class T>
		settings::Range<T> EditRange(const settings::FieldView& a_field)
		{
			const auto& min = a_field.editMinimum ? a_field.editMinimum : a_field.minimum;
			const auto& max = a_field.editMaximum ? a_field.editMaximum : a_field.maximum;
			settings::Range<T> range;
			if (min && std::holds_alternative<T>(*min))
				range.min = std::get<T>(*min);
			if (max && std::holds_alternative<T>(*max))
				range.max = std::get<T>(*max);
			return range;
		}

		// The variable's control; returns the edit and the possibly changed value.
		ui::EditResult EditValue(const settings::FieldView& a_field, settings::Value& a_value)
		{
			const ui::FieldSpec spec{ a_field.key };
			const std::string hidden = "##" + a_field.key;
			return std::visit([&](auto& a_v) -> ui::EditResult {
				using T = std::remove_cvref_t<decltype(a_v)>;
				if constexpr (std::same_as<T, std::string> || std::same_as<T, settings::Float2> || std::same_as<T, settings::Float8> || std::same_as<T, settings::StringList>) {
					dmui::ui::TextDisabled("Not editable here");
					return {};
				} else if constexpr (std::same_as<T, settings::Float3> || std::same_as<T, settings::Color4>) {
					return ui::EditControl(hidden.c_str(), spec, a_v, settings::Range<T>{});
				} else {
					return ui::EditControl(hidden.c_str(), spec, a_v, EditRange<T>(a_field));
				}
			},
				a_value);
		}
	}

	std::string SceneOverrideEditor::DrawLocationPicker()
	{
		std::vector<dmui::ChoiceOption<std::string>> options;
		const auto add = [&](std::string a_key, const RE::TESForm* a_form) {
			if (!a_key.empty() && !std::ranges::contains(options, a_key, &dmui::ChoiceOption<std::string>::value))
				options.push_back({ a_key, a_form ? engine::DescribeLocationTarget(*a_form) : a_key, a_key, true });
		};
		const auto here = engine::GetLocationTargets(engine::GetWhereabouts());
		for (const auto* form : here)
			add(engine::FormKey(form), form);
		if (_location.empty() && !options.empty())
			_location = options.back().value;
		add(_location, engine::LookupFormKey(_location));
		for (auto* feature : FeatureManager::Get().GetAll()) {
			const auto* live = feature->GetLiveSettings();
			if (!live)
				continue;
			for (const auto& key : live->overrides.Keys(scene::Layer::kLocation)) {
				const auto target = key.substr(0, key.find('@'));
				add(target, engine::LookupFormKey(target));
			}
		}
		if (const auto pick = ui::PickChoice<std::string>({ "cs-editor-overrides-place", { .label = "Place", .help = "Where you are now, from the widest place to the cell, then every other place that has overrides. A narrower place wins." } }, _location, options))
			_location = *pick;
		return _location;
	}

	std::string SceneOverrideEditor::DrawTarget(const RE::TESWeather* a_weather)
	{
		using scene::Layer;
		static const std::array layers{
			dmui::ChoiceOption<Layer>{ Layer::kTimeOfDay, "Time of Day", "time-of-day" },
			dmui::ChoiceOption<Layer>{ Layer::kWeather, "Weather", "weather" },
			dmui::ChoiceOption<Layer>{ Layer::kInterior, "Interior", "interior" },
			dmui::ChoiceOption<Layer>{ Layer::kLocation, "Location", "location" }
		};
		if (const auto pick = ui::PickChoice<Layer>({ "cs-editor-overrides-layer", { .label = "Applies to", .help = "Outdoors, weather overrides win over time of day. Indoors, neither applies and the interior overrides do. Location overrides win over all of them." } }, _layer, layers))
			_layer = *pick;
		if (_layer == Layer::kInterior)
			return std::string(scene::kInteriorKey);

		std::string target;
		if (_layer == Layer::kWeather) {
			target = engine::FormKey(a_weather);
			if (target.empty()) {
				dmui::ui::TextDisabled("No weather selected, or the weather has no source plugin.");
				return {};
			}
			dmui::ui::Text("Editing: %s", engine::DescribeWeather(a_weather).c_str());
		} else if (_layer == Layer::kLocation) {
			target = DrawLocationPicker();
			if (target.empty()) {
				dmui::ui::TextDisabled("Load a game to pick a place.");
				return {};
			}
		}

		const bool periodOnly = _layer == Layer::kTimeOfDay;
		static const std::vector<dmui::ChoiceOption<std::string>> periods{
			{ "", "All Day", "all-day", true }, { "dawn", "Dawn", "dawn", true }, { "sunrise", "Sunrise", "sunrise", true },
			{ "day", "Day", "day", true }, { "sunset", "Sunset", "sunset", true }, { "dusk", "Dusk", "dusk", true }, { "night", "Night", "night", true }
		};
		if (periodOnly && _period.empty())
			_period = "day";
		if (const auto pick = ui::PickChoice<std::string>({ "cs-editor-overrides-period", { .label = "Period", .help = "A period's value replaces the all-day value and blends into the next period." } }, _period,
				std::span{ periods }.subspan(periodOnly ? 1 : 0)))
			_period = *pick;
		return scene::EntryKey(target, _period);
	}

	void SceneOverrideEditor::Draw(const RE::TESWeather* a_weather)
	{
		const ui::Section section{ "cs-editor-overrides", "Scene Overrides" };
		if (!section)
			return;
		const auto key = DrawTarget(a_weather);
		if (key.empty())
			return;
		const bool periodic = _layer != scene::Layer::kInterior && !_period.empty();
		if (!_error.empty()) {
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "%s", _error.c_str());
		}

		for (auto* feature : FeatureManager::Get().GetAll()) {
			auto* live = feature->GetLiveSettings();
			if (!live)
				continue;
			auto& overrides = live->overrides;
			auto variables = overrides.GetVariables(_layer);
			if (periodic)
				std::erase_if(variables, [](const settings::FieldView& a_field) { return !scene::CanBlend(a_field.defaultValue); });
			if (variables.empty())
				continue;
			const auto stored = overrides.Get(_layer, key);
			auto profile = stored.value_or(toml::table{ { scene::kEnabledKey, false } });
			std::size_t overridden = 0;
			for (const auto& variable : variables)
				overridden += profile.contains(variable.key);

			const auto id = std::format("cs-editor-overrides-{}", feature->GetName());
			const ui::Section featureSection{ id.c_str(), std::string(feature->GetDisplayName()).c_str(),
				ui::Collapsible{ .count = overridden, .framed = false } };
			if (!featureSection)
				continue;
			bool changed = false, completed = false;
			bool enabled = profile[scene::kEnabledKey].value_or(false);
			if (ui::EditSetting({ id + "-enabled", { .label = "Enable these overrides" } }, enabled, false).changed) {
				profile.insert_or_assign(scene::kEnabledKey, enabled);
				changed = completed = true;
			}
			bool clear = false;
			{
				const dmui::DisabledScope disabled{ !overrides.IsOwn(_layer, key) };
				clear = ui::DrawActionField(
					{ id + "-clear", { .label = "Clear overrides", .help = "Removes your overrides of this feature here. Overrides from an enabled preset come back." } },
					[](const char* a_label) {
						const bool pressed = dmui::ui::Button(std::format("Clear{}", a_label).c_str());
						return ui::EditResult{ pressed, pressed };
					})
				            .changed;
			}

			const auto base = live->SceneBase();
			for (const auto& variable : variables) {
				bool active = profile.contains(variable.key);
				auto value = base.at(variable.key);
				if (active) {
					if (auto parsed = variable.read(*profile.get(variable.key)))
						value = *parsed;
				}
				bool toggled = false;
				// Reset drops the override.
				const auto edit = ui::DrawField(
					{ id + "-" + variable.key, { .label = variable.description.empty() ? variable.key : variable.description, .help = variable.help } },
					active,
					[&](const char*) {
						toggled = dmui::ui::Checkbox(("##override-" + variable.key).c_str(), &active);
						ui::Tooltip("Override %s here", variable.key.c_str());
						dmui::ui::SameLine();
						const dmui::DisabledScope disabled{ !active };
						return EditValue(variable, value);
					},
					[&] { active = false; });
				if (!active && profile.contains(variable.key)) {
					profile.erase(variable.key);
					changed = completed = true;
				}
				if (toggled)
					changed = completed = true;
				if (active && (edit.changed || !profile.contains(variable.key))) {
					settings::WriteValue(profile, variable.key, value);
					changed = true;
				}
				completed |= edit.completed;
			}

			const auto name = feature->GetName();
			if (changed || clear) {
				std::string error;
				if (!overrides.Set(_layer, key, clear ? nullptr : &profile, error)) {
					_error = std::format("{}: {}", feature->GetDisplayName(), error);
					continue;
				}
				_error.clear();
				_unsaved.emplace(name);
			}
			// A released slider completes on a later frame than its last change.
			if (!(completed || clear) || !_unsaved.contains(name))
				continue;
			feature_config::WriteResult saved;
			FeatureManager::Get().RecordChange(*feature, [&] { saved = overrides.Save(_layer); });
			if (saved)
				_unsaved.erase(_unsaved.find(name));
			else
				Menu::ShowToast(saved.error, 6.0, DMUI_STATUS_SEVERITY_ERROR, std::string(feature->GetDisplayName()));
		}
	}
}
