#include "Scenes.h"

#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "Render/FrameState.h"
#include "Settings/LiveSettings.h"
#include "World/Climate.h"
#include "World/EditorIDs.h"
#include "World/GameTime.h"
#include "World/Sky.h"
#include "World/Weather.h"

#include <RE/B/BGSKeyword.h>
#include <RE/B/BGSLocation.h>
#include <RE/I/ImageSpaceManager.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/Setting.h>
#include <RE/S/Sky.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFile.h>
#include <RE/T/TESImageSpace.h>
#include <RE/T/TESObjectCELL.h>
#include <RE/T/TESRegion.h>
#include <RE/T/TESRegionList.h>
#include <RE/T/TESWeather.h>
#include <RE/T/TESWorldSpace.h>

namespace cs::features::post_processing
{
	namespace
	{
		constexpr auto kSceneDirectory = "Data/F4SE/Plugins/FO4CommunityShaders/PostProcessing";

		std::string FormKey(std::string_view category, const RE::TESForm* form)
		{
			if (form)
				if (const auto* file = form->GetFile(0))
					return std::format("{}/{}", category, engine::FormatWeatherKey(form->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu), file->GetFilename()));
			return {};
		}

		// Take a snapshot only when the category changes. Keep strings, never form pointers.
		std::vector<std::pair<std::string, std::string>> ListForms(std::string_view category)
		{
			std::vector<std::pair<std::string, std::string>> forms;
			auto* data = RE::TESDataHandler::GetSingleton();
			if (!data)
				return forms;
			const auto collect = [&]<class T>() {
				for (auto* form : data->GetFormArray<T>()) {
					auto key = FormKey(category, form);
					if (key.empty())
						continue;
					auto name = engine::GetEditorID(form);
					if constexpr (std::same_as<T, RE::BGSKeyword>) {
						name = form->formEditorID.c_str();
						if (!name.starts_with("LocType"))
							continue;
					}
					auto label = name.empty() ? key : std::format("{} ({})", name, key);
					forms.emplace_back(std::move(label), std::move(key));
				}
			};
			if (category == "weather")
				collect.operator()<RE::TESWeather>();
			else if (category == "world")
				collect.operator()<RE::TESWorldSpace>();
			else if (category == "image")
				collect.operator()<RE::TESImageSpace>();
			else if (category == "type")
				collect.operator()<RE::BGSKeyword>();
			else if (category == "region")
				collect.operator()<RE::TESRegion>();
			else if (category == "location")
				collect.operator()<RE::BGSLocation>();
			else if (category == "cell")
				collect.operator()<RE::TESObjectCELL>();
			std::ranges::sort(forms);
			return forms;
		}

		SceneContext CaptureScene(const SceneLayers* layers)
		{
			const auto needs = [&](std::string_view category) { return !layers || layers->HasRules(category); };
			SceneContext c;
			c.interior = engine::IsInterior();
			c.hour = engine::GetGameHour().value_or(12.f);
			if (!c.interior && (!layers || !layers->Empty())) {
				const auto weather = engine::SnapshotWeather();
				c.weather = engine::WeatherKey(weather.current);
				c.previous = engine::WeatherKey(weather.previous);
				c.weight = std::isfinite(weather.transitionPct) ? weather.transitionPct : 0.f;
			}
			if (const auto* sky = RE::Sky::GetSingleton(); sky && sky->currentClimate) {
				const auto timing = engine::climate::GetTiming(*sky->currentClimate);
				constexpr float unit = engine::climate::kHoursPerTimingUnit;
				const auto collection = RE::GameSettingCollection::GetSingleton();
				const auto* setting = collection ? collection->GetSetting("fDaytimeColorExtension") : nullptr;
				const float extension = setting ? setting->GetFloat() : .5f;
				const float dawn = std::max(0.f, timing.sunrise.begin * unit - extension);
				const float day = timing.sunrise.end * unit;
				const float sunset = timing.sunset.begin * unit;
				const float night = std::min(23.99f, timing.sunset.end * unit + extension);
				if (dawn < day && day < sunset && sunset < night)
					c.starts = { dawn, (dawn + day) * .5f, day, sunset, (sunset + night) * .5f, night };
			}
			const auto add = [&](std::string_view type, const RE::TESForm* form) {
				if (auto key = FormKey(type, form); !key.empty())
					c.locations.push_back(std::move(key));
			};
			// The active base image space identifies the layer. FO4 still blends its live cinematic modifiers.
			const auto* manager = RE::ImageSpaceManager::GetSingleton();
			auto* data = RE::TESDataHandler::GetSingleton();
			if (manager && data && needs("image/")) {
				const auto* active = manager->overRideBaseData ? manager->overRideBaseData : manager->baseData;
				for (auto* image : data->GetFormArray<RE::TESImageSpace>())
					if (image && &image->data == active) {
						add("image", image);
						break;
					}
			}
			if (!needs("image/") && !needs("world/") && !needs("cell/") && !needs("location/") &&
				!needs("type/") && !needs("region/"))
				return c;
			if (const auto* player = RE::PlayerCharacter::GetSingleton()) {
				if (auto* cell = player->GetParentCell()) {
					if (!c.interior) {
						c.place.cell = cell->GetFormID();
						if (const auto* world = player->GetWorldSpace()) {
							c.place.world = world->GetFormID();
							add("world", world);
						}
					}
					const auto* location = player->GetCurrentLocation();
					if (!location)
						location = cell->GetLocation();
					if (location && needs("type/")) {
						// Only the innermost location contributes types. Resolve ties by form key.
						const auto first = c.locations.size();
						location->ForEachKeyword([&](const RE::BGSKeyword* key) {
							if (std::string_view(key->formEditorID.c_str()).starts_with("LocType"))
								add("type", key);
							return RE::BSContainer::ForEachResult::kContinue;
						});
						auto start = c.locations.begin() + first;
						std::sort(start, c.locations.end());
						c.locations.erase(std::unique(start, c.locations.end()), c.locations.end());
					}
					if (!c.interior && needs("region/")) {
						const auto* sky = RE::Sky::GetSingleton();
						const auto* region = SceneContext::SelectRegion(sky ? sky->currentRegion : nullptr, *cell);
						if (region)
							c.place.region = region->GetFormID();
						add("region", region);
					}
					std::vector<const RE::BGSLocation*> parents;
					for (auto* loc = location; loc && std::ranges::find(parents, loc) == parents.end(); loc = loc->parentLoc)
						parents.push_back(loc);
					for (auto it = parents.rbegin(); it != parents.rend(); ++it)
						add("location", *it);
					add("cell", cell);
				}
			}
			return c;
		}
	}

	void Scenes::DrawEditor(const Settings& base)
	{
		const ui::Section section{ "post-scenes", "Scene overrides", ui::Collapsible{} };
		if (section) {
			bool preview = previewBase.load();
			if (dmui::ui::Checkbox("Preview base grade without scene overrides", &preview))
				previewBase = preview;
			if (dmui::ui::Button("Reload scene files")) {
				Reload();
				panel = {};
			}
			if (loadError)
				dmui::ui::Text("Could not load scene files. Check the log. Previous settings are still in use.");
			if (render::GetFrameState().mainOrLoading || settings::liveComparisonActive.load()) {
				dmui::ui::Text("Edit scenes in game with preset comparison off.");
				return;
			}
			try {
				DrawFields(base);
			} catch (const std::exception& e) {
				panel.message = e.what();
			}
			if (!panel.message.empty())
				dmui::ui::Text("%s", panel.message.c_str());
		}
	}

	void Scenes::DrawFields(const Settings& base)
	{
		// Keep the selected form stable if the player changes cells with the menu open.
		if (dmui::ui::Button("Refresh current location") || (panel.targets.empty() && panel.message.empty())) {
			panel = {};
			panel.document = SceneEdits::Read(kSceneDirectory);
			auto scene = CaptureScene(nullptr);
			panel.targets = std::move(scene.locations);
			panel.targets.insert(panel.targets.begin(), { "time", "interior" });
			panel.target = panel.targets.back();
			if (!scene.weather.empty())
				panel.targets.push_back("weather/" + scene.weather);
			// Keep old overrides editable when their cell or plugin is no longer loaded.
			for (const auto& [name, table] : panel.document)
				if (name.str() != "time" && name.str() != "interior" && table.is_table())
					for (const auto& [id, entry] : *table.as_table()) {
						const auto key = std::format("{}/{}", name.str(), id.str());
						if (entry.is_table() && !std::ranges::contains(panel.targets, key))
							panel.targets.push_back(key);
					}
		}
		if (panel.targets.empty())
			return;
		if (dmui::ui::BeginCombo("Browse", panel.category.empty() ? "Current and saved scenes" : panel.category.c_str())) {
			for (const auto* category : { "", "weather", "world", "image", "type", "region", "location", "cell" })
				if (dmui::ui::Selectable(*category ? category : "Current and saved scenes", panel.category == category)) {
					panel.category = category;
					panel.search.clear();
					panel.forms = ListForms(category);
				}
			dmui::ui::EndCombo();
		}
		if (!panel.category.empty())
			static_cast<void>(ui::EditControl("Filter forms", { "scene-filter" }, panel.search, settings::Range<std::string>{}));
		if (dmui::ui::BeginCombo("Scene", panel.target.c_str())) {
			const auto choice = [&](const auto& label, const auto& target) {
				if (dmui::ui::Selectable(label.c_str(), panel.target == target)) {
					panel.target = target;
					panel.period.clear();
					panel.value.reset();
				}
			};
			if (panel.category.empty()) {
				for (const auto& label : panel.targets)
					choice(label, label);
			} else {
				const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : int(c); };
				for (const auto& [label, target] : panel.forms)
					if (panel.search.empty() || !std::ranges::search(label, panel.search, {}, fold, fold).empty())
						choice(label, target);
			}
			dmui::ui::EndCombo();
		}
		const bool interior = panel.target == "interior";
		const bool weather = panel.target.starts_with("weather/");
		if (weather)
			dmui::ui::Text("CS Editor weather values take precedence over these period settings.");
		if (!interior && dmui::ui::BeginCombo("Period", panel.period.empty() ? "All day" : panel.period.c_str())) {
			if (dmui::ui::Selectable("All day", panel.period.empty())) {
				panel.period.clear();
				panel.value.reset();
			}
			for (const auto name : SceneLayers::names) {
				if (dmui::ui::Selectable(name.data(), panel.period == name)) {
					panel.period = name;
					panel.value.reset();
				}
			}
			dmui::ui::EndCombo();
		}

		SceneEdits::Address path;
		const auto split = panel.target.find('/');
		path.push_back(panel.target.substr(0, split));
		if (split != std::string::npos)
			path.push_back(panel.target.substr(split + 1));
		if (!panel.period.empty())
			path.push_back(panel.period);
		const auto* table = SceneEdits::Find(panel.document, path);
		const auto& schema = SceneEdits::Fields();
		const bool continuous = SceneEdits::Continuous(path);
		if (continuous && !SceneEdits::Numeric(schema[panel.field].defaultValue)) {
			panel.field = std::ranges::find(schema, "exposure_ev", &settings::FieldView::key) - schema.begin();
			panel.value.reset();
		}
		if (dmui::ui::BeginCombo("Setting", schema.at(panel.field).description.c_str())) {
			for (std::size_t i = 0; i < schema.size(); ++i) {
				const auto& field = schema[i];
				if (continuous && !SceneEdits::Numeric(field.defaultValue))
					continue;
				const bool saved = table && table->contains(field.key);
				const auto label = std::format("{}{} ({})", saved ? "* " : "", field.description, field.key);
				if (dmui::ui::Selectable(label.c_str(), i == panel.field)) {
					panel.field = i;
					panel.value.reset();
				}
			}
			dmui::ui::EndCombo();
		}
		const auto& field = schema.at(panel.field);
		const auto* saved = table ? table->get(field.key) : nullptr;
		if (!panel.value) {
			panel.message.clear();
			const auto document = settings::SerializeFull(kSchema, base);
			const auto* node = saved ? saved : document.get(field.key);
			if (!node)
				throw std::runtime_error("Missing base setting.");
			const auto parsed = field.read(*node);
			if (!parsed)
				throw std::runtime_error(parsed.error());
			panel.value = *parsed;
			const auto duration = table ? (*table)["entryTransitions"][field.key].value<float>() : std::optional<float>{};
			panel.custom = duration.has_value();
			panel.seconds = duration.value_or(5.f);
		}
		dmui::ui::Text("%s", saved ? "Editing saved override" : "New override starting from the base grade");
		if (field.minimum && field.maximum)
			dmui::ui::Text("Range %s to %s", settings::FormatValue(*field.minimum).c_str(), settings::FormatValue(*field.maximum).c_str());
		std::visit([&]<class T>(T& value) {
			if constexpr (settings::FloatArray<T>) {
				for (std::size_t i = 0; i < value.size(); ++i)
					static_cast<void>(dmui::ui::InputScalar(std::format("Component {}##scene", i + 1).c_str(), &value[i]));
			} else if constexpr (std::same_as<T, std::string>) {
				if (field.key == "currentTonemapper") {
					if (dmui::ui::BeginCombo("Curve##scene", value.c_str())) {
						for (const auto& choice : kCurves)
							if (dmui::ui::Selectable(choice.text.data(), value == choice.text))
								value = choice.text;
						dmui::ui::EndCombo();
					}
				} else {
					static_cast<void>(ui::EditControl("Value##scene", { "scene-value" }, value, settings::Range<T>{}));
				}
			} else if constexpr (std::same_as<T, bool>) {
				static_cast<void>(dmui::ui::Checkbox("Value##scene", &value));
			} else if constexpr (std::is_arithmetic_v<T>) {
				static_cast<void>(dmui::ui::InputScalar("Value##scene", &value));
			}
		},
			*panel.value);
		if (!interior && !continuous && SceneEdits::Numeric(field.defaultValue)) {
			static_cast<void>(dmui::ui::Checkbox("Custom entry time", &panel.custom));
			if (panel.custom)
				static_cast<void>(dmui::ui::InputScalar("Seconds##scene", &panel.seconds));
		}
		const bool paused = SceneEdits::Paused(table, field.key);
		if (paused)
			dmui::ui::Text("Paused here, including matching entries from other files. Saving resumes this value.");
		const bool save = dmui::ui::Button("Save scene value");
		const bool remove = saved && dmui::ui::Button("Remove scene value");
		const bool pause = dmui::ui::Button(paused ? "Resume this setting" : "Pause this setting here");

		if (table && dmui::ui::Button("Copy saved settings from this scene")) {
			panel.source = path;
			panel.targetsToCopy.clear();
			panel.sourceLabel = panel.target + (panel.period.empty() ? "" : " / " + panel.period);
			panel.replace = false;
		}
		bool paste = false;
		if (!panel.source.empty()) {
			dmui::ui::Text("Copy from %s", panel.sourceLabel.c_str());
			if (panel.source != path) {
				if (panel.targetsToCopy.contains(path)) {
					if (dmui::ui::Button("Remove destination"))
						panel.targetsToCopy.erase(path);
				} else if (dmui::ui::Button("Add destination"))
					panel.targetsToCopy.insert(path);
			}
			if (!interior && dmui::ui::Button("Add all six periods for this scene"))
				SceneEdits::AddPeriods(panel.targetsToCopy, path, panel.source);
			if (!panel.targetsToCopy.empty()) {
				for (const auto& target : panel.targetsToCopy) {
					std::string label = target.front();
					for (std::size_t i = 1; i < target.size(); ++i)
						label += " / " + target[i];
					dmui::ui::Text("%s", label.c_str());
				}
				if (dmui::ui::Button("Clear destinations"))
					panel.targetsToCopy.clear();
			}
			if (!panel.targetsToCopy.empty() || panel.source != path) {
				static_cast<void>(dmui::ui::Checkbox("Replace conflicting settings", &panel.replace));
				const auto counts = panel.targetsToCopy.empty() ?
				                        SceneEdits::Transfer(panel.document, panel.source, path, panel.replace) :
				                        SceneEdits::Preview(panel.document, panel.source, panel.targetsToCopy, panel.replace);
				dmui::ui::Text("%u to copy, %u conflicts, %u incompatible", counts.copied, counts.conflicts, counts.incompatible);
				paste = counts.copied && dmui::ui::Button(panel.targetsToCopy.empty() ? "Paste into this scene" : "Paste into listed destinations");
			}
			if (dmui::ui::Button("Cancel copy")) {
				panel.source.clear();
				panel.targetsToCopy.clear();
			}
		}
		if (save || remove || pause || paste) {
			if (paste) {
				if (panel.targetsToCopy.empty())
					panel.targetsToCopy.insert(path);
				SceneEdits::CopyBatch(kSceneDirectory, panel.document, panel.source, panel.targetsToCopy, panel.replace);
				panel.targetsToCopy.clear();
			} else if (pause)
				SceneEdits::Pause(kSceneDirectory, panel.document, path, field.key, !paused);
			else
				SceneEdits::Save(kSceneDirectory, panel.document, path, field.key, remove ? nullptr : &*panel.value,
					panel.custom ? std::optional{ panel.seconds } : std::nullopt);
			panel.replace = false;
			Reload();
			panel.document = SceneEdits::Read(kSceneDirectory);
			panel.value.reset();
		}
	}

	const Settings& Scenes::Resolve(const Settings& base) noexcept
	{
		const auto state = render::GetFrameState();
		if (frame == state.engineFrame)
			return current ? *current : base;
		current = nullptr;
		const auto version = profiles.Revision();
		const bool load = reload.exchange(false);
		if (load || version != revision) {
			try {
				if (load || !layers) {
					auto next = SceneLayers::Load(kSceneDirectory);
					next->SetWeather(profiles.Serialize());
					layers.swap(next);
					loadError = false;
				} else {
					layers->SetWeather(profiles.Serialize());
				}
			} catch (const std::exception& e) {
				loadError = true;
				cs::log::Get("cs.feature.postprocessing")->warn("Keeping previous scene settings. {}", e.what());
				// A broken scene file at startup must not disable the editor's independent weather profiles.
				if (!layers) {
					try {
						layers = std::make_unique<SceneLayers>(toml::table{});
						layers->SetWeather(profiles.Serialize());
					} catch (const std::exception& profileError) {
						cs::log::Get("cs.feature.postprocessing")->warn("Cannot load weather overrides. {}", profileError.what());
					}
				}
			}
			revision = version;
		}
		try {
			if (layers && (base.skyrim_scenes || !layers->Empty())) {
				if (!frame || *frame + 1 != state.engineFrame || state.HasReset() || state.mainOrLoading)
					layers->Reset();
				if (!state.mainOrLoading) {
					const auto* timer = RE::BSTimer::GetSingleton();
					const float dt = timer && !state.paused ? timer->realTimeDelta : 0.f;
					current = &layers->Resolve(base, CaptureScene(layers.get()), dt, previewBase.load());
				}
			}
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->warn("Cannot resolve scene grade. {}", e.what());
			layers.reset();
		}
		frame = state.engineFrame;
		return current ? *current : base;
	}
}
