#include "Menu/Menu.h"

#include "Feature.h"
#include "Host/HostClient.h"
#include "Menu/SettingWidgets.h"
#include "Render/FrameDispatcher.h"
#include "Settings/PresetManager.h"
#include "Utils/StringCompare.h"
#include "World/FormKey.h"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>

namespace cs
{
	namespace
	{
		std::string Join(const std::vector<std::string>& a_items)
		{
			std::string text;
			for (const auto& item : a_items)
				text += (text.empty() ? "" : ", ") + item;
			return text;
		}

		std::string FeatureName(std::string_view a_key)
		{
			for (const auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
				if (feature->GetConfigKey() == a_key)
					return std::string(feature->GetDisplayName());
			}
			return std::string(a_key);
		}

		std::string FeatureNames(const std::vector<std::string>& a_keys)
		{
			std::vector<std::string> names;
			for (const auto& key : a_keys)
				names.push_back(FeatureName(key));
			return Join(names);
		}

		std::string PresetName(std::string_view a_identity)
		{
			const auto* preset = PresetManager::Get().Find(a_identity);
			return preset ? preset->name : std::string(a_identity.substr(std::min<std::size_t>(2, a_identity.size())));
		}

		// Nothing for an empty text.
		void DrawLabeled(const std::string& a_id, std::string_view a_label, std::string_view a_text, ui::Tone a_tone = ui::Tone::kInherit)
		{
			if (!a_text.empty())
				ui::DrawTextField({ a_id, { .label = a_label } }, a_text, a_tone);
		}

		constexpr const char* kCancel = "Cancel";

		struct Compatibility
		{
			std::string version, features, plugins;
			// The player must confirm: it probably does not work here.
			bool severe = false;
		};

		Compatibility CheckCompatibility(const Preset& a_preset)
		{
			Compatibility result;
			const auto& manifest = a_preset.manifest;
			const auto gap = CompareVersion(manifest.csVersion, { Plugin::VERSION[0], Plugin::VERSION[1], Plugin::VERSION[2] });
			if (gap != VersionGap::kNone)
				result.version = std::format("Made for Community Shaders {}. This version ({}.{}.{}) is {}.", manifest.csVersion,
					Plugin::VERSION[0], Plugin::VERSION[1], Plugin::VERSION[2],
					gap == VersionGap::kMajor ? "a major version behind, so the preset may not work" : "slightly older");
			std::vector<std::string> missing;
			for (const auto& key : manifest.requiredFeatures) {
				auto features = FeatureManager::Get().GetAll();
				if (std::ranges::none_of(features, [&](const Feature* a_feature) { return a_feature->GetConfigKey() == key; }))
					missing.push_back(FeatureName(key));
			}
			if (!missing.empty())
				result.features = std::format("Uses features that are not loaded: {}.", Join(missing));
			missing.clear();
			for (const auto& plugin : manifest.requiredPlugins) {
				if (!engine::IsPluginLoaded(plugin))
					missing.push_back(plugin);
			}
			if (!missing.empty())
				result.plugins = std::format("Made with plugins that are not in your load order: {}.", Join(missing));
			result.severe = gap == VersionGap::kMajor || !result.features.empty();
			return result;
		}

		std::string CountSettings(const feature_config::Overlap& a_overlap)
		{
			return std::format("{} setting{}", a_overlap.settings, a_overlap.settings == 1 ? "" : "s");
		}

		std::string DescribeEdits(const Preset& a_preset, const feature_config::Overlap& a_edits)
		{
			return std::format("{} sets {} you have changed ({}). Your changes are kept and still win.",
				a_preset.name, CountSettings(a_edits), FeatureNames(a_edits.features));
		}
	}

	// a_run(manager, error) changes the presets at the frame boundary.
	void Menu::RunPresetChange(std::string a_done, std::function<bool(PresetManager&, std::string&)> a_run)
	{
		render::PostToFrame([done = std::move(a_done), run = std::move(a_run)] {
			std::string error;
			if (run(PresetManager::Get(), error))
				ShowToast(done, 2.5f, dmui::Severity::kSuccess, "Presets");
			else
				ShowToast(error, 6.0f, dmui::Severity::kError, "Presets");
		});
	}

	void Menu::EnablePreset(const std::string& a_identity)
	{
		RunPresetChange(std::format("Enabled {}", PresetName(a_identity)), [a_identity](PresetManager& a_presets, std::string& a_error) {
			if (!a_presets.Enable(a_identity, a_error))
				return false;
			// The page asks about the player's own values once it draws again.
			Menu::Get()._presetToResolve = a_identity;
			return true;
		});
	}

	void Menu::DrawEnabledPresets()
	{
		const auto& enabled = PresetManager::Get().Enabled();
		if (enabled.empty())
			return;
		ui::DrawActionField({ "home-presets", { .label = "Enabled presets" } }, [&] {
			const ui::Layout row{ "presets", { ui::Fill(), ui::Fit() } };
			if (!row)
				return;
			row.Next();
			ui::Text(Join(enabled | std::views::reverse | std::views::transform(PresetName) | std::ranges::to<std::vector>()), { .wrap = true });
			row.Next();
			if (ui::Button({ .label = "Browse" }))
				host::HostClient::Get().SelectPage(host::HostPageKind::kPresets);
		});
	}

	void Menu::DrawPresetStack()
	{
		const ui::Section section{ "section-preset-stack", { .title = "Enabled Presets" } };
		if (!section)
			return;
		const auto& enabled = PresetManager::Get().Enabled();
		ui::Text(enabled.empty() ? "No preset is enabled. Settings you have not changed use their defaults." :
								   "When two presets set the same thing, the higher one wins. Your own changes always win.",
			{ .wrap = true });
		for (const auto& identity : enabled | std::views::reverse) {
			const auto* preset = PresetManager::Get().Find(identity);
			const auto label = PresetName(identity) + (preset ? preset->error.empty() ? "" : " (cannot be used)" : " (not installed)");
			ui::DrawActionField({ "preset-stack-" + identity, { .label = label } }, [&] {
				const ui::Layout buttons{ "buttons", { ui::Fit(), ui::Fit(), ui::Fit() } };
				if (!buttons)
					return;
				buttons.Next();
				if (ui::Button({ .label = "Raise", .enabled = identity != enabled.back() }))
					RunPresetChange(std::format("Raised {}", PresetName(identity)), [identity](PresetManager& a_presets, std::string& a_error) { return a_presets.Move(identity, true, a_error); });
				buttons.Next();
				if (ui::Button({ .label = "Lower", .enabled = identity != enabled.front() }))
					RunPresetChange(std::format("Lowered {}", PresetName(identity)), [identity](PresetManager& a_presets, std::string& a_error) { return a_presets.Move(identity, false, a_error); });
				buttons.Next();
				if (ui::Button({ .label = "Disable" }))
					RunPresetChange(std::format("Disabled {}", PresetName(identity)), [identity](PresetManager& a_presets, std::string& a_error) { return a_presets.Disable(identity, a_error); });
			});
		}
	}

	void Menu::DrawPresetChoice()
	{
		using Options = std::vector<ui::Option<std::string>>;
		const auto& presets = PresetManager::Get();
		ui::DrawActionField({ "preset-search", { .label = "Search" } }, [&] {
			ui::TextInput("search", _presetSearch, { .hint = "Name, author, description or tag", .style = ui::TextInputStyle::kSearch });
		});
		Options tags;
		for (const auto& preset : presets.List()) {
			for (const auto& tag : preset.manifest.tags) {
				const auto lower = util::ToLowerAscii(tag);
				if (!lower.empty() && !std::ranges::contains(tags, lower, &ui::Option<std::string>::value))
					tags.push_back({ lower, tag });
			}
		}
		if (!std::ranges::contains(tags, _presetTag, &ui::Option<std::string>::value))
			_presetTag.clear();
		if (!tags.empty()) {
			std::ranges::sort(tags, {}, &ui::Option<std::string>::value);
			tags.insert(tags.begin(), { {}, "All" });
			ui::PickChoice<std::string>({ "preset-tag", { .label = "Tag" } }, _presetTag, tags);
		}

		const auto matches = [&](const Preset& a_preset) {
			const auto& manifest = a_preset.manifest;
			const auto holds = [&](std::string_view a_text) { return util::ContainsIgnoreCase(a_text, _presetSearch.Text()); };
			return (_presetTag.empty() || std::ranges::contains(manifest.tags, _presetTag, util::ToLowerAscii)) &&
			       (holds(a_preset.name) || holds(manifest.author) || holds(manifest.description) || std::ranges::any_of(manifest.tags, holds));
		};
		Options options;
		bool found = false;
		for (const auto& preset : presets.List()) {
			const bool match = matches(preset);
			found |= match;
			if (match || preset.identity == _selectedPreset)
				options.push_back({ preset.identity, std::format("{}{}{}", preset.name, preset.builtin ? " (built in)" : "", presets.IsEnabled(preset.identity) ? " (enabled)" : "") });
		}
		if (!found)
			ui::Text("No preset matches.", { .tone = ui::Tone::kDisabled });
		ui::PickChoice<std::string>({ "preset-selection", { .label = "Preset" } }, _selectedPreset, options);
	}

	void Menu::DrawPresetDetails()
	{
		const ui::Section section{ "section-preset-list", { .title = "Installed Presets" } };
		if (!section)
			return;
		auto& presets = PresetManager::Get();
		const auto& list = presets.List();
		const auto refresh = [] {
			RunPresetChange("Presets reread", [](PresetManager& a_presets, std::string& a_error) { return a_presets.Reload(a_error); });
		};
		if (list.empty()) {
			if (ui::DrawButtonField({ "preset-refresh", { .label = "No presets yet", .help = "Export one below, or add one with your mod manager." } }, "Refresh"))
				refresh();
			return;
		}
		if (!presets.Find(_selectedPreset))
			_selectedPreset = list.front().identity;
		DrawPresetChoice();

		const auto& preset = *presets.Find(_selectedPreset);
		_presetGallery.Draw(preset, presets.Revision());
		const auto& manifest = preset.manifest;
		const bool enabled = presets.IsEnabled(preset.identity);
		DrawLabeled("preset-description", "Description", manifest.description.empty() ? "No description provided." : manifest.description);
		DrawLabeled("preset-author", "Author", manifest.author);
		DrawLabeled("preset-version", "Version", manifest.version);
		DrawLabeled("preset-tags", "Tags", Join(manifest.tags));
		std::vector<std::string> features;
		if (const auto* held = preset.layer["features"].as_table()) {
			for (const auto& [key, value] : *held)
				features.emplace_back(key.str());
		}
		DrawLabeled("preset-features", "Sets", FeatureNames(features));
		DrawLabeled("preset-error", "Cannot be used", preset.error, ui::Tone::kError);
		const auto compatibility = CheckCompatibility(preset);
		DrawLabeled("preset-compatibility-version", "Version warning", compatibility.version, ui::Tone::kWarning);
		DrawLabeled("preset-compatibility-features", "Feature warning", compatibility.features, ui::Tone::kWarning);
		DrawLabeled("preset-compatibility-plugins", "Plugin warning", compatibility.plugins, ui::Tone::kWarning);

		bool below = false;
		for (const auto& other : presets.Enabled()) {
			const auto* rival = presets.Find(other);
			if (rival == &preset) {
				below = true;
			} else if (const auto overlap = rival ? feature_config::Compare(preset.layer, rival->layer) : feature_config::Overlap{}; overlap.settings) {
				// Enabling puts a preset on top of the others.
				DrawLabeled("preset-conflict-" + other, "Conflicts with " + rival->name,
					std::format("Different values for {} ({}). {} {}.", CountSettings(overlap), FeatureNames(overlap.features), below ? rival->name : preset.name,
						enabled ? "wins" : "would win"));
			}
		}
		const auto edits = feature_config::CompareEdits(preset.layer);
		if (edits.settings)
			DrawLabeled("preset-edits", "Your changes", DescribeEdits(preset, edits));
		if (manifest.url.starts_with("https://")) {
			const std::array links{ ui::Link{ .label = "Open web page", .open = { .target = manifest.url } } };
			ui::LinkRow("preset-link", links);
		}
		if (ui::DrawButtonField({ "preset-folder", { .label = "Preset folder" } }, "Open"))
			OpenPath(preset.path, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT);

		const ui::Layout buttons{ "preset-buttons", { ui::Fit(), ui::Fit(), ui::Fit(), ui::Fit(), ui::Fit() } };
		if (!buttons)
			return;
		buttons.Next();
		if (enabled) {
			if (ui::Button({ .label = "Disable" }))
				RunPresetChange(std::format("Disabled {}", preset.name), [identity = preset.identity](PresetManager& a_presets, std::string& a_error) { return a_presets.Disable(identity, a_error); });
		} else if (ui::Button({ .label = "Enable", .enabled = preset.error.empty() }) && !_dialog.Active()) {
			if (compatibility.severe) {
				StartDialog({ .title = "Enable Preset", .body = std::format("{} {}\n\nEnable it anyway?", compatibility.version, compatibility.features), .acceptLabel = "Enable", .cancelLabel = kCancel },
					[identity = preset.identity](std::string_view) -> std::optional<std::string> {
						EnablePreset(identity);
						return std::nullopt;
					});
			} else {
				EnablePreset(preset.identity);
			}
		}
		buttons.Next();
		if (ui::Button({ .label = "Use Preset Values", .tooltip = "Goes back to this preset's values and drops your own.", .enabled = enabled && edits.settings }))
			RunPresetChange(std::format("Using the values of {}", preset.name), [identity = preset.identity](PresetManager& a_presets, std::string& a_error) { return a_presets.UseValues(identity, a_error); });
		buttons.Next();
		if (ui::Button({ .label = "Fill Export Form", .tooltip = "Fills in the form below, so you can export it again with your settings.", .enabled = !preset.builtin && preset.error.empty() })) {
			_presetExport = PresetExport{ .name = preset.name, .manifest = manifest, .features = { features.begin(), features.end() } };
			std::ranges::copy(FindPictures(preset.path, manifest), _presetExport->pictures.begin());
		}
		buttons.Next();
		if (ui::Button({ .label = "Delete", .enabled = !preset.builtin }) && !_dialog.Active()) {
			StartDialog({ .title = "Delete Preset", .body = std::format("Delete preset '{}'? The file and its pictures are removed from disk. This cannot be undone.", preset.name), .acceptLabel = "Delete", .cancelLabel = kCancel },
				[identity = preset.identity, name = preset.name](std::string_view) -> std::optional<std::string> {
					RunPresetChange(std::format("Deleted {}", name), [identity](PresetManager& a_presets, std::string& a_error) { return a_presets.Delete(identity, a_error); });
					return std::nullopt;
				});
		}
		buttons.Next();
		if (ui::Button({ .label = "Refresh" }))
			refresh();
	}

	void Menu::DrawPresetExport()
	{
		const auto features = PresetManager::ExportableFeatures();
		if (!_presetExport) {
			_presetExport.emplace();
			for (const auto* feature : features)
				_presetExport->features.insert(feature->GetConfigKey());
		}
		auto& form = *_presetExport;
		const ui::Section section{ "section-preset-export", { .title = "Export Preset", .count = static_cast<std::uint32_t>(form.features.size()), .collapsible = true, .collapsed = true } };
		if (!section)
			return;
		ui::Text("Saves the settings of the features you tick, yours and those from presets.", { .wrap = true });
		ui::EditSetting({ "preset-export-name", { .label = "Name", .help = "Letters, digits, underscore and hyphen. Using an existing name replaces that preset." } }, form.name, std::string{});
		std::apply([&](const auto&... a_fields) {
			([&] {
				// Export fills in the first two; the pictures have their own rows.
				if (!std::ranges::contains(std::array<std::string_view, 5>{ "cs_version", "required_features", "logo", "cover", "screenshots" }, a_fields.key))
					ui::EditSetting(a_fields, form.manifest, PresetManifest{}, ui::FieldPresentation{});
			}(),
				...);
		},
			kPresetManifest.fields);
		DrawPresetPictureChoices(form);
		ui::EditSetting({ "preset-export-entries", { .label = "Scene overrides and record edits", .help = "Adds your weather, time, place and record edits." } }, form.keyedSections, true);
		for (const auto* feature : features) {
			const auto key = feature->GetConfigKey();
			const std::string name(feature->GetDisplayName());
			bool included = form.features.contains(key);
			if (ui::EditSetting({ "preset-export-" + key, { .label = name } }, included, true).changed) {
				if (included)
					form.features.insert(key);
				else
					form.features.erase(key);
			}
		}
		bool exporting = false;
		if (const ui::Layout buttons{ "export-buttons", { ui::Fit(), ui::Fit() } }; buttons) {
			buttons.Next();
			if (ui::Button({ .label = "Clear Features" }))
				form.features.clear();
			buttons.Next();
			exporting = ui::Button({ .label = "Export" });
		}
		if (!exporting || _dialog.Active())
			return;
		const auto start = [form](bool a_replace) {
			RunPresetChange(std::format("Exported {}", form.name), [form, a_replace](PresetManager& a_presets, std::string& a_error) {
				if (!a_presets.Export(form, a_replace, a_error))
					return false;
				// The export renamed the files the form pointed at.
				const auto* saved = a_presets.Find(MakePresetIdentity(false, form.name));
				if (auto& current = Menu::Get()._presetExport; current && current->name == form.name && saved) {
					auto files = FindPictures(saved->path, saved->manifest);
					for (std::size_t kind = 0; kind < files.size(); ++kind) {
						if (current->pictures[kind])
							current->pictures[kind] = std::move(files[kind]);
					}
				}
				return true;
			});
		};
		const auto* replaced = PresetManager::Get().Find(MakePresetIdentity(false, form.name));
		if (!replaced) {
			start(false);
			return;
		}
		std::vector<std::string> removed;
		for (const auto* feature : features) {
			if (const auto key = feature->GetConfigKey(); !form.features.contains(key) && replaced->layer["features"][key])
				removed.push_back(key);
		}
		const auto body = std::format("Replace preset '{}' with your current settings?{} This cannot be undone.", form.name,
			removed.empty() ? "" : std::format(" It loses its settings for {}, which you did not tick.", FeatureNames(removed)));
		StartDialog({ .title = "Replace Preset", .body = body, .acceptLabel = "Replace", .cancelLabel = kCancel },
			[start](std::string_view) -> std::optional<std::string> {
				start(true);
				return std::nullopt;
			});
	}

	void Menu::DrawPresets()
	{
		if (!_presetToResolve.empty() && !_dialog.Active()) {
			const auto identity = std::exchange(_presetToResolve, {});
			const auto* preset = PresetManager::Get().Find(identity);
			const auto edits = preset ? feature_config::CompareEdits(preset->layer) : feature_config::Overlap{};
			if (edits.settings) {
				const auto body = DescribeEdits(*preset, edits) + " Use the preset's values to drop them.";
				StartDialog({ .title = "Preset Under Your Changes", .body = body, .acceptLabel = "Use Preset Values", .cancelLabel = "Keep My Changes" },
					[identity](std::string_view) -> std::optional<std::string> {
						RunPresetChange(std::format("Using the values of {}", PresetName(identity)), [identity](PresetManager& a_presets, std::string& a_error) { return a_presets.UseValues(identity, a_error); });
						return std::nullopt;
					});
			}
		}
		DrawPresetStack();
		DrawPresetDetails();
		DrawPresetExport();
	}
}
