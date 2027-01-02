#include "SceneOverrideEditor.h"

#include "Feature.h"
#include "Menu/EditSession.h"
#include "Menu/SettingWidgets.h"
#include "RecordPicker.h"
#include "World/CelestialTransition.h"
#include "World/EditorIDs.h"
#include "World/FormKey.h"
#include "World/GameTime.h"
#include "World/Location.h"
#include "World/SceneResolver.h"

#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWeather.h"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>
#include <utility>

namespace cs::features::cs_editor
{
	std::string SceneOverrideEditor::DrawLocationPicker()
	{
		std::vector<ui::Option<std::string>> options;
		const auto add = [&](std::string a_key, const RE::TESForm* a_form) {
			if (!a_key.empty() && !std::ranges::contains(options, a_key, &ui::Option<std::string>::value))
				options.push_back({ a_key, a_form ? engine::DescribeLocationTarget(*a_form) : a_key });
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
		ui::PickChoice<std::string>({ "cs-editor-overrides-place", { .label = "Place", .help = "Smaller places win over larger ones." } }, _location, options);
		ui::DrawActionField({ "cs-editor-overrides-other-place", { .label = "Other Place", .help = "Edit a place without going there." } }, [&] {
			const auto other = PickRecord("cs-editor-overrides-other-place", nullptr,
				{ .records = &engine::GetAllLocationTargets, .placeholder = "Pick a place", .label = &engine::DescribeLocationTarget, .searchLabel = true });
			if (other)
				_location = engine::FormKey(*other);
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
			ui::Option<Layer>{ Layer::kTimeOfDay, "Time of Day" },
			ui::Option<Layer>{ Layer::kWeather, "Weather" },
			ui::Option<Layer>{ Layer::kInterior, "Interior" },
			ui::Option<Layer>{ Layer::kLocation, "Location" }
		};
		ui::PickChoice<Layer>({ "cs-editor-overrides-layer", { .label = "Applies to", .help = "Location wins, then weather, then time of day. Interiors have their own." } }, _layer, layers);
		if (_layer == Layer::kInterior)
			return std::string(scene::kInteriorKey);

		std::string target;
		if (_layer == Layer::kWeather) {
			target = engine::FormKey(a_weather);
			if (target.empty()) {
				ui::Text("No weather here, or it has no plugin.", { .tone = ui::Tone::kDisabled });
				return {};
			}
			ui::DrawTextField({ "cs-editor-overrides-editing", { .label = "Editing" } }, engine::DescribeForm(a_weather));
		} else if (_layer == Layer::kLocation) {
			target = DrawLocationPicker();
			if (target.empty()) {
				ui::Text("Load a game to pick a place.", { .tone = ui::Tone::kDisabled });
				return {};
			}
		}

		DrawPeriodPicker(_layer == Layer::kTimeOfDay);
		return scene::EntryKey(target, _period);
	}

	void SceneOverrideEditor::DrawPeriodPicker(bool a_periodOnly)
	{
		static const auto periods = [] {
			std::vector<ui::Option<std::string>> options{ { "", "All Day" } };
			for (const auto& [key, name] : std::views::zip(scene::kPeriods, scene::kPeriodNames))
				options.push_back({ std::string(key), name });
			return options;
		}();
		const auto hour = engine::GetGameHour();
		if (hour && (a_periodOnly || !_period.empty()) && (_period.empty() || std::abs(*hour - _periodHour) > 0.01f)) {
			_period = scene::kPeriods[scene::GetPeriodAt(*hour)];
			_periodHour = *hour;
		}
		const auto picked = ui::PickChoice<std::string>(
			{ "cs-editor-overrides-period", { .label = "Period", .help = "Picking one moves the clock there and stops it while you edit. Its values replace the all-day ones." } }, _period,
			std::span{ periods }.subspan(a_periodOnly ? 1 : 0));
		if (picked.changed && !_period.empty()) {
			_periodHour = scene::GetPeriodMiddle(static_cast<std::size_t>(std::ranges::find(scene::kPeriods, _period) - scene::kPeriods.begin()));
			engine::SetGameHour(_periodHour);
			engine::RequestTimeJumpTransition();
		}
		_periodEdited |= !_period.empty();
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
		std::vector<ui::Option<Entry>> options{ { {}, "Pick a scene", false } };
		auto live = FeatureManager::Get().GetAll() | std::views::filter([](Feature* a_feature) { return a_feature->GetLiveSettings() != nullptr; });
		for (auto* feature : live) {
			for (const auto layer : { scene::Layer::kTimeOfDay, scene::Layer::kWeather, scene::Layer::kInterior, scene::Layer::kLocation }) {
				for (const auto& key : feature->GetLiveSettings()->overrides.Keys(layer)) {
					const Entry entry{ layer, key };
					if (entry != here && !std::ranges::contains(options, entry, &ui::Option<Entry>::value))
						options.push_back({ entry, scene::DescribeEntry(layer, key) });
				}
			}
		}
		const ui::Disabled disabled{ options.size() == 1 };
		Entry from;
		if (!ui::PickChoice<Entry>({ "cs-editor-overrides-copy", { .label = "Copy from", .help = "Adds the overrides of another scene to this one." } }, from, options))
			return;

		Entries copies;
		for (auto* feature : live) {
			if (auto merged = feature->GetLiveSettings()->overrides.Merge(from.layer, from.key, _layer, a_key))
				copies.emplace_back(feature, std::move(merged));
		}
		if (copies.empty())
			ui::EditSession::Report({ false, "This scene cannot take any of those overrides." });
		else
			SaveEntries(a_key, copies);
	}

	void SceneOverrideEditor::DrawClear(const std::string& a_key)
	{
		Entries own;
		for (auto* feature : FeatureManager::Get().GetAll()) {
			if (const auto* live = feature->GetLiveSettings(); live && live->overrides.IsOwn(_layer, a_key))
				own.emplace_back(feature, std::nullopt);
		}
		ui::DrawActionField({ "cs-editor-overrides-clear", { .label = "Clear scene", .help = "Removes your overrides here from every feature. Preset overrides stay." } }, [&] {
			if (ui::Button({ .label = "Clear All", .enabled = !own.empty() }))
				_clearing = a_key;
			if (_clearing != a_key)
				return;
			// A host dialog needs the open menu; the editor window has none.
			bool open = true, confirmed = false;
			if (const ui::Popup popup{ "confirm", open }; popup) {
				if (const ui::Layout width{ "width", { ui::Units(18.0f) } }; width) {
					width.Next();
					ui::Text(std::format("Remove your overrides of {} from {} feature{}?", scene::DescribeEntry(_layer, a_key), own.size(), own.size() == 1 ? "" : "s"), { .wrap = true });
				}
				if (const ui::Layout row{ "buttons", { ui::Fit(), ui::Fit() } }; row) {
					row.Next();
					confirmed = ui::Button({ .label = "Clear", .style = ui::ButtonStyle::kPrimary });
					row.Next();
					open &= !ui::Button({ .label = "Cancel" });
				}
			}
			if (confirmed)
				SaveEntries(a_key, own);
			if (confirmed || !open)
				_clearing.clear();
		});
	}

	void SceneOverrideEditor::SaveEntries(const std::string& a_key, const Entries& a_entries) const
	{
		FeatureManager::Get().RecordChange("Scene overrides", a_entries | std::views::keys | std::ranges::to<std::vector>(), [&] {
			for (const auto& [feature, entry] : a_entries) {
				auto& overrides = feature->GetLiveSettings()->overrides;
				feature_config::WriteResult saved;
				saved.success = overrides.Set(_layer, a_key, entry ? &*entry : nullptr, saved.error);
				ui::EditSession::Report(saved ? overrides.Save(_layer) : saved);
			}
		});
	}

	void SceneOverrideEditor::Draw(const RE::TESWeather* a_weather, float a_transitionSeconds, ui::EditSession& a_edits)
	{
		const ui::Section section{ "cs-editor-overrides", { .title = "Scene Overrides" } };
		if (!section)
			return;
		const auto key = DrawTarget(a_weather);
		if (key.empty())
			return;
		DrawCopy(key);
		DrawClear(key);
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
			std::uint32_t overridden = 0;
			for (const auto& variable : variables)
				overridden += profile.contains(variable.key);

			const auto id = std::format("cs-editor-overrides-{}", feature->GetName());
			const ui::Section featureSection{ id, { .title = std::string(feature->GetDisplayName()), .count = overridden, .collapsible = true, .collapsed = true } };
			if (!featureSection)
				continue;
			const auto apply = [&](std::string_view a_part, ui::Edit a_edit, const toml::table* a_profile) {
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
			const auto switched = ui::EditSetting({ id + "-enabled", { .label = "Enable these overrides", .help = "Turn off to pause them. Their values stay." } }, enabled, false);
			if (switched.changed)
				profile.insert_or_assign(scene::kEnabledKey, enabled);
			apply(scene::kEnabledKey, switched, &profile);
			if (ui::DrawButtonField({ id + "-clear", { .label = "Clear overrides", .help = "Removes your overrides here. Preset overrides stay." } }, "Clear", overrides.IsOwn(_layer, key))) {
				apply("clear", { true, true }, nullptr);
				continue;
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
					[&]() -> ui::Edit {
						drawn = true;
						const ui::Layout row{ "override", { ui::Fit(), ui::Fill() } };
						if (!row)
							return {};
						row.Next();
						toggled = ui::Toggle("active", active).changed;
						ui::TooltipText("Override it here.");
						row.Next();
						const ui::Disabled disabled{ !active };
						return ui::EditValue(variable, value);
					},
					[&] { active = false; });
				// A tick shows at once, also while the overrides were paused.
				if (toggled && active)
					profile.insert_or_assign(scene::kEnabledKey, true);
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
