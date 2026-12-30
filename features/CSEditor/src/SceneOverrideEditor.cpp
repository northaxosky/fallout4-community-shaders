#include "SceneOverrideEditor.h"

#include "Feature.h"
#include "Menu/EditSession.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "RecordPicker.h"
#include "World/EditorIDs.h"
#include "World/FormKey.h"
#include "World/Location.h"

#include <DearModdingUI/UI.h>

#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cs::features::cs_editor
{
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
		if (const auto pick = ui::PickChoice<std::string>({ "cs-editor-overrides-place", { .label = "Place", .help = "Smaller places win over larger ones." } }, _location, options))
			_location = *pick;
		ui::DrawActionField({ "cs-editor-overrides-other-place", { .label = "Other Place", .help = "Edit a place without going there." } }, [&](const char* a_label) {
			const auto other = PickRecord(a_label, nullptr,
				{ .records = &engine::GetAllLocationTargets, .placeholder = "Pick a place", .label = &engine::DescribeLocationTarget, .searchLabel = true });
			if (other)
				_location = engine::FormKey(*other);
			return ui::EditResult{};
		});
		return _location;
	}

	std::string SceneOverrideEditor::DrawTarget(const RE::TESWeather* a_weather)
	{
		using scene::Layer;
		// Weather and time of day do nothing indoors, so the page follows the player.
		const auto* cell = engine::GetWhereabouts().cell;
		const bool interior = cell && cell->IsInterior();
		if (std::exchange(_interior, interior) != interior) {
			if (interior && _layer != Layer::kLocation)
				_outside = std::exchange(_layer, Layer::kInterior);
			else if (!interior && _layer == Layer::kInterior)
				_layer = _outside;
		}
		static const std::array layers{
			dmui::ChoiceOption<Layer>{ Layer::kTimeOfDay, "Time of Day", "time-of-day" },
			dmui::ChoiceOption<Layer>{ Layer::kWeather, "Weather", "weather" },
			dmui::ChoiceOption<Layer>{ Layer::kInterior, "Interior", "interior" },
			dmui::ChoiceOption<Layer>{ Layer::kLocation, "Location", "location" }
		};
		if (const auto pick = ui::PickChoice<Layer>({ "cs-editor-overrides-layer", { .label = "Applies to", .help = "Location wins, then weather, then time of day. Interiors have their own." } }, _layer, layers))
			_layer = *pick;
		if (_layer == Layer::kInterior)
			return std::string(scene::kInteriorKey);

		std::string target;
		if (_layer == Layer::kWeather) {
			target = engine::FormKey(a_weather);
			if (target.empty()) {
				dmui::ui::TextDisabled("No weather here, or it has no plugin.");
				return {};
			}
			dmui::ui::Text("Editing: %s", engine::DescribeForm(a_weather).c_str());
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
		if (const auto pick = ui::PickChoice<std::string>({ "cs-editor-overrides-period", { .label = "Period", .help = "Replaces the all-day value in its period." } }, _period,
				std::span{ periods }.subspan(periodOnly ? 1 : 0)))
			_period = *pick;
		return scene::EntryKey(target, _period);
	}

	void SceneOverrideEditor::Draw(const RE::TESWeather* a_weather, float a_transitionSeconds, ui::EditSession& a_edits)
	{
		const ui::Section section{ "cs-editor-overrides", "Scene Overrides" };
		if (!section)
			return;
		const auto key = DrawTarget(a_weather);
		if (key.empty())
			return;
		const bool periodic = _layer != scene::Layer::kInterior && !_period.empty();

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
			if (_layer == scene::Layer::kLocation)
				variables.insert(variables.begin(), scene::TransitionField());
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
			const auto apply = [&](std::string_view a_part, ui::EditResult a_edit, const toml::table* a_profile) {
				a_edits.Update(
					std::format("{}-{}-{}", id, key, a_part), a_edit,
					[&](std::string& a_error) { return overrides.Set(_layer, key, a_profile, a_error); },
					[feature, &overrides, layer = _layer] {
						feature_config::WriteResult saved;
						FeatureManager::Get().RecordChange(*feature, [&] { saved = overrides.Save(layer); });
						return saved;
					});
			};
			bool enabled = profile[scene::kEnabledKey].value_or(false);
			const auto switched = ui::EditSetting({ id + "-enabled", { .label = "Enable these overrides" } }, enabled, false);
			if (switched.changed)
				profile.insert_or_assign(scene::kEnabledKey, enabled);
			apply(scene::kEnabledKey, switched, &profile);
			{
				const dmui::DisabledScope disabled{ !overrides.IsOwn(_layer, key) };
				if (ui::DrawButtonField({ id + "-clear", { .label = "Clear overrides", .help = "Removes your overrides here. Preset overrides stay." } }, "Clear")) {
					apply("clear", { true, true }, nullptr);
					continue;
				}
			}

			auto base = live->SceneBase();
			base.emplace(scene::kTransitionKey, a_transitionSeconds);
			for (const auto& variable : variables) {
				bool active = profile.contains(variable.key);
				auto value = base.at(variable.key);
				if (active) {
					if (auto parsed = variable.read(*profile.get(variable.key)))
						value = *parsed;
				}
				bool drawn = false, toggled = false;
				// Reset drops the override.
				auto edit = ui::DrawField(
					{ id + "-" + variable.key, { .label = variable.description.empty() ? variable.key : variable.description, .help = variable.help } },
					active,
					[&](const char*) {
						drawn = true;
						toggled = dmui::ui::Checkbox(("##override-" + variable.key).c_str(), &active);
						ui::Tooltip("Override it here.");
						dmui::ui::SameLine();
						const dmui::DisabledScope disabled{ !active };
						return ui::EditValue(variable, value);
					},
					[&] { active = false; });
				edit.changed |= toggled;
				edit.completed |= toggled;
				if (edit.changed && active)
					settings::WriteValue(profile, variable.key, value);
				else if (edit.changed)
					profile.erase(variable.key);
				if (drawn)
					apply(variable.key, edit, &profile);
			}
		}
	}
}
