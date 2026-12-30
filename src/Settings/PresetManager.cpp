#include "Settings/PresetManager.h"

#include "Feature.h"
#include "Log.h"
#include "Settings/FeatureConfig.h"
#include "Settings/LiveSettings.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/AtomicFile.h"
#include "Utils/DirectoryScan.h"
#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

namespace cs
{
	namespace
	{
		auto* L = log::Get("cs.presets");

		constexpr std::string_view kUserRoot = "Data\\F4SE\\Plugins\\FO4CommunityShaders\\Presets";
		constexpr std::string_view kBuiltinRoot = "Data\\F4SE\\Plugins\\FO4CommunityShaders\\Presets\\Builtin";

		// Drops features that take no part in presets.
		void DropUnshared(Preset& a_preset)
		{
			auto* features = a_preset.layer["features"].as_table();
			for (auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
				if (!feature->SharesLiveSettings() && features && features->erase(feature->GetConfigKey()))
					a_preset.warnings.push_back(std::format("features.{}: a preset cannot set this feature; ignoring", feature->GetConfigKey()));
			}
			if (a_preset.error.empty() && (!features || features->empty()))
				a_preset.error = "It holds no settings that this version can use.";
		}

		// The feature's own defaults, without the enabled presets.
		bool HasDefaultValues(const settings::LiveSettingsAccess& a_live)
		{
			const auto values = a_live.SceneBase();
			return std::ranges::all_of(a_live.SceneSchema(), [&](const settings::FieldView& a_field) { return values.at(a_field.key) == a_field.defaultValue; });
		}

		void DropPictures(const std::filesystem::path& a_preset, const PresetManifest& a_old, const PresetManifest& a_kept)
		{
			for (const auto& file : RemovePictures(a_preset, a_old, a_kept))
				L->warn("Could not delete the picture {}", util::PathToUtf8(file));
		}

		void Scan(std::string_view a_root, bool a_builtin, std::vector<Preset>& a_out)
		{
			const std::filesystem::path root(a_root);
			std::error_code ec;
			if (!std::filesystem::is_directory(root, ec))
				return;
			util::ForEachDirectoryEntry(root, ec, [&](const std::filesystem::directory_entry& a_entry) {
				std::error_code entryError;
				const auto stem = util::PathToUtf8(a_entry.path().stem());
				if (!a_entry.is_regular_file(entryError) || a_entry.path().extension() != ".toml" || stem.empty() || stem.front() == '.')
					return;
				auto preset = ReadPreset(a_entry.path(), a_builtin);
				DropUnshared(preset);
				for (const auto& warning : preset.warnings)
					L->warn("Preset {}: {}", preset.name, warning);
				if (!preset.error.empty())
					L->warn("Preset {} cannot be used: {}", preset.name, preset.error);
				a_out.push_back(std::move(preset));
			});
		}
	}

	PresetManager& PresetManager::Get()
	{
		static PresetManager instance;
		return instance;
	}

	const Preset* PresetManager::Find(std::string_view a_identity) const
	{
		const auto found = std::ranges::find(_presets, a_identity, &Preset::identity);
		return found == _presets.end() ? nullptr : &*found;
	}

	bool PresetManager::IsEnabled(std::string_view a_identity) const { return std::ranges::contains(_enabled, a_identity); }

	void PresetManager::Refresh()
	{
		++_revision;
		_presets.clear();
		Scan(kBuiltinRoot, true, _presets);
		Scan(kUserRoot, false, _presets);
		std::ranges::sort(_presets, {}, &Preset::identity);
	}

	void PresetManager::InstallBase() const
	{
		std::vector<const Preset*> stack;
		for (const auto& identity : _enabled) {
			if (const auto* preset = Find(identity); preset && preset->error.empty())
				stack.push_back(preset);
			else
				L->warn("Enabled preset '{}' is {}", identity, preset ? "unusable" : "not installed");
		}
		FeatureManager::Get().SetBase(StackPresets(stack));
	}

	bool PresetManager::SaveStack(std::string& a_err) const
	{
		const auto result = feature_config::UpdateTopLevelSection("preset",
			settings::SerializeFull(settings::core::kPreset, settings::core::Preset{ .enabled = _enabled }));
		a_err = result.error;
		return result.success;
	}

	void PresetManager::LoadAtBoot()
	{
		const auto stored = settings::ParseCoreSection(settings::core::kPreset, feature_config::GetRoot(), "preset");
		_enabled.clear();
		for (const auto& identity : stored.enabled) {
			if (auto lower = util::ToLowerAscii(identity); !std::ranges::contains(_enabled, lower))
				_enabled.push_back(std::move(lower));
		}
		Refresh();
		if (!stored.active.empty() || stored.autoLoadOnBoot) {
			std::string error;
			const auto active = util::ToLowerAscii(stored.active);
			if (stored.autoLoadOnBoot && !active.empty() && !IsEnabled(active)) {
				_enabled.push_back(active);
				// Auto-load used to copy the preset over the player's values.
				if (const auto* preset = Find(active))
					error = feature_config::DropEdits(preset->layer).error;
			}
			if (!error.empty() || !SaveStack(error))
				L->error("Could not move the auto-load preset to the enabled presets: {}", error);
			else
				L->info("Moved preset '{}' from auto-load ({}) to the enabled presets", active, stored.autoLoadOnBoot ? "on" : "off");
		}
		InstallBase();
		if (!_enabled.empty())
			L->info("Enabled presets, lowest priority first: {}", settings::FormatValue(_enabled));
	}

	bool PresetManager::Apply(settings::StringList a_enabled, std::string& a_err)
	{
		if (settings::liveComparisonActive.load(std::memory_order_acquire)) {
			a_err = settings::kComparisonRefusal;
			return false;
		}
		auto previous = std::exchange(_enabled, std::move(a_enabled));
		if (!SaveStack(a_err)) {
			_enabled = std::move(previous);
			return false;
		}
		InstallBase();
		if (FeatureManager::Get().LoadAllSettings(a_err)) {
			L->info("Enabled presets, lowest priority first: {}", settings::FormatValue(_enabled));
			return true;
		}
		_enabled = std::move(previous);
		InstallBase();
		if (std::string error; !SaveStack(error))
			L->error("Could not restore the enabled presets: {}", error);
		return false;
	}

	bool PresetManager::Enable(std::string_view a_identity, std::string& a_err)
	{
		const auto* preset = Find(a_identity);
		if (!preset || !preset->error.empty()) {
			a_err = preset ? preset->error : "The preset is not installed.";
			return false;
		}
		auto enabled = _enabled;
		std::erase(enabled, a_identity);
		enabled.emplace_back(a_identity);
		return Apply(std::move(enabled), a_err) && DropBaseEdits(a_err);
	}

	bool PresetManager::DropBaseEdits(std::string& a_err)
	{
		// An equal value left as the player's own would outlive the preset.
		const auto dropped = feature_config::DropBaseEdits();
		a_err = dropped.error;
		return dropped && FeatureManager::Get().LoadAllSettings(a_err);
	}

	bool PresetManager::Disable(std::string_view a_identity, std::string& a_err)
	{
		auto enabled = _enabled;
		std::erase(enabled, a_identity);
		return Apply(std::move(enabled), a_err);
	}

	bool PresetManager::Move(std::string_view a_identity, bool a_raise, std::string& a_err)
	{
		auto enabled = _enabled;
		const auto found = std::ranges::find(enabled, a_identity);
		if (found == enabled.end() || (a_raise ? std::next(found) == enabled.end() : found == enabled.begin()))
			return true;
		std::iter_swap(found, a_raise ? std::next(found) : std::prev(found));
		return Apply(std::move(enabled), a_err);
	}

	bool PresetManager::UseValues(std::string_view a_identity, std::string& a_err)
	{
		if (settings::liveComparisonActive.load(std::memory_order_acquire)) {
			a_err = settings::kComparisonRefusal;
			return false;
		}
		const auto* preset = Find(a_identity);
		if (!preset)
			return true;
		const auto dropped = feature_config::DropEdits(preset->layer);
		a_err = dropped.error;
		return dropped && FeatureManager::Get().LoadAllSettings(a_err);
	}

	bool PresetManager::Reload(std::string& a_err)
	{
		Refresh();
		return Apply(_enabled, a_err);
	}

	bool PresetManager::Delete(std::string_view a_identity, std::string& a_err)
	{
		const auto* preset = Find(a_identity);
		if (!preset || preset->builtin) {
			a_err = "Only your own presets can be deleted.";
			return false;
		}
		const auto path = preset->path;
		const auto manifest = preset->manifest;
		if (IsEnabled(a_identity) && !Disable(a_identity, a_err))
			return false;
		std::error_code ec;
		if (!std::filesystem::remove(path, ec)) {
			a_err = std::format("Could not delete {}: {}", util::PathToUtf8(path), ec.message());
			return false;
		}
		DropPictures(path, manifest, {});
		Refresh();
		return true;
	}

	std::vector<Feature*> PresetManager::ExportableFeatures()
	{
		std::vector<Feature*> features;
		for (auto* feature : FeatureManager::Get().GetAll()) {
			if (feature->IsHealthy() && feature->SharesLiveSettings())
				features.push_back(feature);
		}
		return features;
	}

	bool PresetManager::Export(const PresetExport& a_export, bool a_replace, std::string& a_err)
	{
		if (settings::liveComparisonActive.load(std::memory_order_acquire)) {
			a_err = settings::kComparisonRefusal;
			return false;
		}
		if (!ValidatePresetName(a_export.name, a_err))
			return false;
		auto manifest = a_export.manifest;
		manifest.csVersion = std::format("{}.{}.{}", Plugin::VERSION[0], Plugin::VERSION[1], Plugin::VERSION[2]);
		manifest.requiredFeatures.clear();
		toml::table features;
		const auto exportable = ExportableFeatures();
		for (auto* feature : exportable) {
			const auto key = feature->GetConfigKey();
			auto values = a_export.features.contains(key) ? FeatureManager::Get().SnapshotLiveSettings(*feature) : std::nullopt;
			if (!values || values->empty())
				continue;
			toml::table held;
			if (feature->SupportsEnableToggle()) {
				held.insert("enabled", feature->IsSwitchedOn());
				values->erase("enabled");
			}
			held.insert("settings", std::move(*values));
			// Record edits apply without the feature; anything else needs it.
			const auto* live = feature->GetLiveSettings();
			bool records = false, others = feature->SupportsEnableToggle() || !HasDefaultValues(*live);
			if (a_export.keyedSections) {
				for (auto* section : feature->KeyedSections()) {
					auto entries = section->Snapshot();
					if (entries.empty())
						continue;
					(std::ranges::contains(live->overrides.Sections(), section) ? others : records) = true;
					held.insert(section->Name(), std::move(entries));
				}
			}
			if (feature->IsSwitchedOn() && (others || !records))
				manifest.requiredFeatures.push_back(key);
			features.insert(key, std::move(held));
		}
		if (features.empty()) {
			a_err = "Pick at least one feature.";
			return false;
		}
		const auto identity = MakePresetIdentity(false, a_export.name);
		const auto* replaced = a_replace ? Find(identity) : nullptr;
		const auto old = replaced ? replaced->manifest : PresetManifest{};
		auto pictures = replaced ? FindPictures(replaced->path, old) : PictureFiles{};
		if (replaced) {
			if (const auto* held = replaced->layer["features"].as_table()) {
				for (const auto& [key, node] : *held) {
					if (std::ranges::contains(exportable, key.str(), &Feature::GetConfigKey))
						continue;
					features.insert(key, node);
					if (std::ranges::contains(replaced->manifest.requiredFeatures, key.str()))
						manifest.requiredFeatures.emplace_back(key.str());
				}
			}
		}

		AddRequiredPlugins(manifest, features);

		const auto path = std::filesystem::path(kUserRoot) / util::PathFromUtf8(a_export.name + ".toml");
		std::error_code ec;
		if (!a_replace && std::filesystem::exists(path, ec)) {
			a_err = util::PathToUtf8(path) + " already exists. Press Refresh to see it.";
			return false;
		}
		for (std::size_t kind = 0; kind < pictures.size(); ++kind) {
			if (const auto& picked = a_export.pictures[kind])
				pictures[kind] = *picked;
		}
		std::filesystem::create_directories(path.parent_path(), ec);
		if (!SavePictures(path, pictures, manifest, a_err))
			return false;
		if (!util::WriteFileAtomically(path, WritePreset(a_export.name, manifest, toml::table{ { "features", std::move(features) } }))) {
			a_err = "Could not write " + util::PathToUtf8(path);
			return false;
		}
		DropPictures(path, old, manifest);
		Refresh();
		return !IsEnabled(identity) || (Apply(_enabled, a_err) && DropBaseEdits(a_err));
	}
}
