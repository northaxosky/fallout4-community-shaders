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
#include <array>
#include <format>
#include <ranges>
#include <utility>

namespace cs::features::cs_editor
{
	namespace
	{
		// The order of scene::kPeriods.
		constexpr std::array<const char*, scene::kPeriods.size()> kPeriodNames{ "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night" };

		std::string DescribeEntry(scene::Layer a_layer, std::string_view a_key)
		{
			const auto [target, periodKey] = scene::SplitKey(a_key);
			const auto period = std::ranges::find(scene::kPeriods, periodKey);
			const std::string time = period != scene::kPeriods.end() ? kPeriodNames[static_cast<std::size_t>(period - scene::kPeriods.begin())] : "";
			if (a_layer == scene::Layer::kTimeOfDay)
				return time;
			if (a_layer == scene::Layer::kInterior)
				return "Interior";
			const auto* form = engine::LookupFormKey(target);
			const auto name = !form                             ? std::string(target) :
			                  a_layer == scene::Layer::kWeather ? "Weather: " + engine::DescribeForm(form) :
			                                                      engine::DescribeLocationTarget(*form);
			return time.empty() ? name : std::format("{}, {}", name, time);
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
				const std::string target(scene::SplitKey(key).target);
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
		static const auto periods = [] {
			std::vector<dmui::ChoiceOption<std::string>> options{ { "", "All Day", "all-day", true } };
			for (const auto& [key, name] : std::views::zip(scene::kPeriods, kPeriodNames))
				options.push_back({ std::string(key), name, std::string(key), true });
			return options;
		}();
		if (periodOnly && _period.empty())
			_period = "day";
		if (const auto pick = ui::PickChoice<std::string>({ "cs-editor-overrides-period", { .label = "Period", .help = "Replaces the all-day value in its period." } }, _period,
				std::span{ periods }.subspan(periodOnly ? 1 : 0)))
			_period = *pick;
		return scene::EntryKey(target, _period);
	}

	void SceneOverrideEditor::DrawCopy(const std::string& a_key)
	{
		struct Entry
		{
			scene::Layer layer = scene::Layer::kCount;
			std::string key;

			bool operator==(const Entry&) const = default;
		};
		const Entry here{ _layer, a_key };
		std::vector<dmui::ChoiceOption<Entry>> options{ { {}, "Pick a scene", "none", false } };
		auto live = FeatureManager::Get().GetAll() | std::views::filter([](Feature* a_feature) { return a_feature->GetLiveSettings() != nullptr; });
		for (auto* feature : live) {
			for (const auto layer : { scene::Layer::kTimeOfDay, scene::Layer::kWeather, scene::Layer::kInterior, scene::Layer::kLocation }) {
				for (const auto& key : feature->GetLiveSettings()->overrides.Keys(layer)) {
					const Entry entry{ layer, key };
					if (entry != here && !std::ranges::contains(options, entry, &dmui::ChoiceOption<Entry>::value))
						options.push_back({ entry, DescribeEntry(layer, key), key, true });
				}
			}
		}
		const dmui::DisabledScope disabled{ options.size() == 1 };
		const auto from = ui::PickChoice<Entry>({ "cs-editor-overrides-copy", { .label = "Copy from", .help = "Adds the overrides of another scene to this one." } }, Entry{}, options);
		if (!from)
			return;

		std::vector<std::pair<Feature*, toml::table>> copies;
		std::vector<Feature*> features;
		for (auto* feature : live) {
			if (auto merged = feature->GetLiveSettings()->overrides.Merge(from->layer, from->key, _layer, a_key)) {
				copies.emplace_back(feature, std::move(*merged));
				features.push_back(feature);
			}
		}
		if (copies.empty()) {
			ui::EditSession::Report({ false, "This scene cannot take any of those overrides." });
			return;
		}
		FeatureManager::Get().RecordChange("Scene overrides", std::move(features), [&] {
			for (const auto& [feature, entry] : copies) {
				auto& overrides = feature->GetLiveSettings()->overrides;
				feature_config::WriteResult saved;
				saved.success = overrides.Set(_layer, a_key, &entry, saved.error);
				ui::EditSession::Report(saved ? overrides.Save(_layer) : saved);
			}
		});
	}

	void SceneOverrideEditor::Draw(const RE::TESWeather* a_weather, float a_transitionSeconds, ui::EditSession& a_edits)
	{
		const ui::Section section{ "cs-editor-overrides", "Scene Overrides" };
		if (!section)
			return;
		const auto key = DrawTarget(a_weather);
		if (key.empty())
			return;
		DrawCopy(key);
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
