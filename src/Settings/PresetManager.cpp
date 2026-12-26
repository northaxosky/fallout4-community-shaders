#include "Settings/PresetManager.h"

#include "Feature.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/CSUtil.h"
#include "Utils/DirectoryScan.h"
#include "Utils/PathUtf8.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <format>
#include <fstream>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

#include <toml++/toml.hpp>

namespace
{
	auto* L = cs::log::Get("cs.presets");

	constexpr std::string_view kPresetsRoot = "Data\\F4SE\\Plugins\\FO4CommunityShaders\\Presets";
	constexpr std::string_view kPresetsBuiltin = "Data\\F4SE\\Plugins\\FO4CommunityShaders\\Presets\\Builtin";

	struct PresetParticipant
	{
		cs::Feature* feature;
		std::string key;
	};

	bool CollectHealthyPresetParticipants(
		cs::FeatureManager& a_manager,
		std::vector<PresetParticipant>& a_out,
		std::string& a_err)
	{
		a_out.clear();
		for (auto* feature : a_manager.GetAll()) {
			if (!a_manager.PrepareRuntimeCallback(*feature, "PresetManager::Collect")) {
				continue;
			}
			if (!feature->SharesLiveSettings())
				continue;
			std::string key;
			try {
				key = feature->GetConfigKey();
			} catch (...) {
				const auto reason = cs::util::CurrentExceptionMessage();
				a_manager.QuarantineRuntimeCallback(*feature, "PresetManager::Collect", reason);
				a_err = "preset participant metadata threw: " + reason;
				return false;
			}
			a_out.push_back({ feature, std::move(key) });
		}
		return true;
	}

	std::string Iso8601UtcNow()
	{
		return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
	}

	bool IsWindowsReservedName(std::string_view a_name)
	{
		static constexpr std::array<std::string_view, 23> kReserved = { {
			"CON",
			"PRN",
			"AUX",
			"NUL",
			"CLOCK$",
			"COM1",
			"COM2",
			"COM3",
			"COM4",
			"COM5",
			"COM6",
			"COM7",
			"COM8",
			"COM9",
			"LPT1",
			"LPT2",
			"LPT3",
			"LPT4",
			"LPT5",
			"LPT6",
			"LPT7",
			"LPT8",
			"LPT9",
		} };
		for (const auto& r : kReserved) {
			if (REX::STR::IEQUALS(a_name, r))
				return true;
		}
		return false;
	}

	void ScanDir(const std::filesystem::path& a_dir, bool a_builtin, std::vector<cs::PresetMeta>& a_out)
	{
		std::error_code ec;
		if (!std::filesystem::exists(a_dir, ec) || !std::filesystem::is_directory(a_dir, ec)) {
			return;
		}
		cs::util::ForEachDirectoryEntry(a_dir, ec, [&](const std::filesystem::directory_entry& a_entry) {
			std::error_code entryEc;
			const auto& p = a_entry.path();
			if (!a_entry.is_regular_file(entryEc) || p.extension() != ".toml")
				return;
			const auto stem = cs::util::PathToUtf8(p.stem());
			if (stem.empty() || stem.front() == '.')
				return;  // hidden
			cs::PresetMeta meta;
			meta.name = stem;
			meta.identity = cs::MakePresetIdentity(a_builtin ? 'B' : 'U', stem);
			meta.path = p;
			meta.builtin = a_builtin;
			a_out.push_back(std::move(meta));
		});
	}
}

namespace cs
{
	std::string MakePresetIdentity(char a_scope, std::string_view a_name)
	{
		std::string id;
		id.reserve(2 + a_name.size());
		id.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(a_scope))));
		id.push_back(':');
		id.append(REX::STR::TO_LOWER(a_name));
		return id;
	}

	PresetManager::PresetManager() :
		activeIdentity(settings::core::Preset{}.active),
		autoLoadOnBoot(settings::core::Preset{}.autoLoadOnBoot)
	{}

	PresetManager& PresetManager::Get()
	{
		static PresetManager instance;
		return instance;
	}

	void PresetManager::Refresh()
	{
		_entries.clear();
		ScanDir(std::filesystem::path(kPresetsBuiltin), true, _entries);
		ScanDir(std::filesystem::path(kPresetsRoot), false, _entries);

		// Bare names prefer user presets.
		for (std::size_t i = 0; i < _entries.size(); ++i) {
			for (std::size_t j = i + 1; j < _entries.size(); ++j) {
				if (_entries[i].builtin != _entries[j].builtin &&
					REX::STR::IEQUALS(_entries[i].name, _entries[j].name)) {
					L->warn("preset name '{}' exists as both builtin and user; bare-name lookups prefer the user copy",
						_entries[i].name);
				}
			}
		}

		std::sort(_entries.begin(), _entries.end(), [](const PresetMeta& a, const PresetMeta& b) {
			if (a.builtin != b.builtin)
				return a.builtin;
			return REX::STR::TO_LOWER(a.name) < REX::STR::TO_LOWER(b.name);
		});
	}

	const PresetMeta* PresetManager::FindByIdentity(std::string_view a_identity) const
	{
		const std::string needle = REX::STR::TO_LOWER(a_identity);
		for (const auto& e : _entries) {
			if (e.identity == needle)
				return &e;
		}
		return nullptr;
	}

	const PresetMeta* PresetManager::FindByName(std::string_view a_name) const
	{
		const PresetMeta* builtinHit = nullptr;
		const PresetMeta* userHit = nullptr;
		for (const auto& e : _entries) {
			if (REX::STR::IEQUALS(e.name, a_name)) {
				if (e.builtin)
					builtinHit = &e;
				else
					userHit = &e;
			}
		}
		return userHit ? userHit : builtinHit;
	}

	bool PresetManager::Apply(const PresetMeta& a_meta, std::string& a_err)
	{
		auto loaded = feature_config::LoadFile(a_meta.path);
		if (loaded.status != feature_config::FileLoadStatus::kParsed) {
			a_err = loaded.status == feature_config::FileLoadStatus::kMissing ?
			            "preset file not found at " + util::PathToUtf8(a_meta.path) :
			            std::move(loaded.error);
			return false;
		}
		const auto& table = loaded.table;

		const auto* featuresTbl = table["features"].as_table();
		if (!featuresTbl) {
			a_err = "preset has no [features] table";
			return false;
		}

		if (table["meta"]["schema_version"].value<std::int64_t>() != 1) {
			a_err = "preset [meta].schema_version must be 1";
			return false;
		}

		auto& featureManager = FeatureManager::Get();

		std::vector<PresetParticipant> participants;
		if (!CollectHealthyPresetParticipants(
				featureManager,
				participants,
				a_err)) {
			return false;
		}

		struct StageEntry
		{
			Feature* feature;
			toml::table subtable;
			std::string key;
		};
		std::vector<StageEntry> staged;
		staged.reserve(participants.size());
		std::vector<std::string> skipped;

		for (const auto& [key, node] : *featuresTbl) {
			const auto* sub = node.as_table();
			if (!sub)
				continue;
			const auto match = std::ranges::find_if(
				participants,
				[&](const PresetParticipant& a_participant) {
					return key.str() == a_participant.key;
				});
			if (match == participants.end()) {
				L->warn("preset '{}' references feature '{}' which is not healthy-active or participating; skipping",
					a_meta.name, key.str());
				continue;
			}
			if (std::ranges::find(staged, match->feature, &StageEntry::feature) == staged.end()) {
				auto subtable = *sub;
				FeatureManager::SanitizeOverrides(*match->feature, subtable, skipped);
				staged.push_back({ match->feature, std::move(subtable), match->key });
			}
		}
		for (const auto& warning : skipped)
			L->warn("preset '{}': {}", a_meta.name, warning);
		if (staged.empty()) {
			a_err = "preset has no matching healthy active participants";
			return false;
		}

		std::vector<settings::PreparedLiveSettings> prepared;
		for (const auto& entry : staged) {
			try {
				auto value = featureManager.PrepareLiveSettingsFromOverrides(
					*entry.feature, &entry.subtable, nullptr, settings::Persist::kNow, "PresetManager::Finalize", a_err);
				if (!value) {
					a_err = "feature '" + entry.key + "' failed to stage: " + a_err;
					return false;
				}
				prepared.push_back(std::move(*value));
			} catch (...) {
				const auto reason = cs::util::CurrentExceptionMessage();
				featureManager.QuarantineRuntimeCallback(*entry.feature, "PresetManager::Prepare", reason);
				a_err = "feature '" + entry.key + "' staging threw: " + reason;
				return false;
			}
		}
		try {
			if (!settings::ApplyPreparedLiveSettings(prepared)) {
				a_err = "live preset state was swapped, but feature files could not be saved; active preset identity was not persisted; see log";
				Menu::ShowToast("Applied '" + a_meta.name + "' but active preset could not be saved",
					5.0, DMUI_STATUS_SEVERITY_ERROR, a_meta.name);
				return false;
			}
		} catch (...) {
			a_err = "preset finalization failed: " + cs::util::CurrentExceptionMessage();
			return false;
		}

		Select(a_meta);
		if (!SaveCoreConfig()) {
			a_err = "live preset state was swapped, but active preset identity could not be saved";
			L->error("{}", a_err);
			Menu::ShowToast("Applied '" + a_meta.name + "' but active preset could not be saved",
				5.0, DMUI_STATUS_SEVERITY_ERROR, a_meta.name);
			return false;
		}

		L->info("Applied preset: {} ({}, {} feature(s))", a_meta.name,
			a_meta.builtin ? "builtin" : "user", staged.size());
		auto toast = "Applied preset '" + a_meta.name + "'";
		if (!skipped.empty())
			toast += std::format("; {} value{} skipped", skipped.size(), skipped.size() == 1 ? "" : "s");
		Menu::ShowToast(std::move(toast), 2.5, skipped.empty() ? DMUI_STATUS_SEVERITY_INFO : DMUI_STATUS_SEVERITY_WARNING, a_meta.name);
		return true;
	}

	bool PresetManager::Save(const std::filesystem::path& a_path,
		std::string_view a_presetName,
		std::string& a_err,
		bool a_allowOverwrite)
	{
		if (settings::liveComparisonActive) {
			a_err = std::string(settings::kComparisonRefusal);
			return false;
		}
		if (!a_allowOverwrite) {
			std::error_code ec;
			const bool exists = std::filesystem::exists(a_path, ec);
			if (ec) {
				a_err = "failed to check preset file at " + util::PathToUtf8(a_path) + ": " + ec.message();
				return false;
			}
			if (exists) {
				a_err = "preset file already exists at " + util::PathToUtf8(a_path);
				return false;
			}
		}

		toml::table table;
		table.insert_or_assign("features", toml::table{});
		auto& featuresTbl = *table["features"].as_table();

		auto& featureManager = FeatureManager::Get();
		std::vector<PresetParticipant> participants;
		if (!CollectHealthyPresetParticipants(
				featureManager,
				participants,
				a_err)) {
			return false;
		}

		std::size_t emitted = 0;
		for (const auto& participant : participants) {
			if (!featureManager.PrepareRuntimeCallback(
					*participant.feature,
					"PresetManager::Snapshot")) {
				a_err = "feature '" + participant.key + "' lost health before preset export";
				return false;
			}

			toml::table sub;
			try {
				sub = featureManager.SnapshotLiveSettings(*participant.feature).value_or(toml::table{});
			} catch (...) {
				const auto reason = cs::util::CurrentExceptionMessage();
				featureManager.QuarantineRuntimeCallback(*participant.feature, "PresetManager::Snapshot", reason);
				a_err = "feature '" + participant.key + "' preset export threw: " + reason;
				return false;
			}
			if (sub.empty()) {
				continue;
			}
			featuresTbl.insert_or_assign(participant.key, std::move(sub));
			++emitted;
		}

		if (emitted == 0) {
			a_err = "no participating features produced preset state";
			return false;
		}

		table.insert_or_assign("meta", toml::table{});
		auto& meta = *table["meta"].as_table();
		meta.insert_or_assign("name", std::string(a_presetName));
		meta.insert_or_assign("schema_version", static_cast<std::int64_t>(1));
		meta.insert_or_assign("created_by", std::string("FO4CommunityShaders"));
		meta.insert_or_assign("created_at", Iso8601UtcNow());

		std::error_code ec;
		std::filesystem::create_directories(a_path.parent_path(), ec);
		if (ec) {
			a_err = "failed to create preset directory: " + ec.message();
			return false;
		}

		std::ofstream out(a_path, std::ios::binary |
									  (a_allowOverwrite ? std::ios::trunc : std::ios::noreplace));
		if (!out) {
			std::ostringstream oss;
			oss << "failed to open " << util::PathToUtf8(a_path) << " for write";
			a_err = oss.str();
			return false;
		}
		out << table;
		out.close();
		if (!out) {
			std::ostringstream oss;
			oss << "write failed for " << util::PathToUtf8(a_path);
			a_err = oss.str();
			return false;
		}
		return true;
	}

	bool PresetManager::SaveAs(std::string_view a_name, std::string& a_err)
	{
		if (!ValidatePresetName(a_name, _entries, a_err)) {
			a_err = "Invalid name: " + a_err;
			return false;
		}
		const std::string name(a_name);
		if (!Save(std::filesystem::path(kPresetsRoot) / util::PathFromUtf8(name + ".toml"), name, a_err))
			return false;
		Refresh();
		if (const auto* saved = FindByName(name))
			Select(*saved);
		if (!SaveCoreConfig()) {
			a_err = "Preset was saved, but active preset configuration could not be persisted.";
			return false;
		}
		lastError.clear();
		return true;
	}

	bool PresetManager::Overwrite(const PresetMeta& a_meta, std::string& a_err)
	{
		// Refresh invalidates a_meta when it points into the list.
		const auto target = a_meta;
		if (!Save(target.path, target.name, a_err, true))
			return false;
		Refresh();
		Select(target);
		return true;
	}

	void PresetManager::Select(const PresetMeta& a_meta)
	{
		activeIdentity = a_meta.identity;
		activeName = a_meta.name;
		pendingComboIdentity = a_meta.identity;
	}

	void PresetManager::ClearActive()
	{
		activeIdentity.clear();
		activeName.clear();
		pendingComboIdentity.clear();
		autoLoadOnBoot = false;
	}

	bool PresetManager::Delete(const PresetMeta& a_meta, std::string& a_err) const
	{
		if (a_meta.builtin) {
			a_err = "cannot delete builtin preset '" + a_meta.name + "'";
			return false;
		}
		std::error_code ec;
		if (!std::filesystem::remove(a_meta.path, ec) || ec) {
			std::ostringstream oss;
			oss << "delete failed for " << util::PathToUtf8(a_meta.path);
			if (ec)
				oss << ": " << ec.message();
			a_err = oss.str();
			return false;
		}
		return true;
	}

	void PresetManager::LoadCoreConfig()
	{
		const settings::core::Preset defaults;
		activeIdentity = defaults.active;
		activeName.clear();
		autoLoadOnBoot = defaults.autoLoadOnBoot;

		const auto preset = settings::ParseCoreSection(settings::core::kPreset, cs::feature_config::GetRoot(), "preset");
		activeIdentity = REX::STR::TO_LOWER(preset.active);
		autoLoadOnBoot = preset.autoLoadOnBoot;
	}

	bool PresetManager::SaveCoreConfig()
	{
		const auto p = settings::SerializeFull(settings::core::kPreset, settings::core::Preset{
																			.active = activeIdentity,
																			.autoLoadOnBoot = autoLoadOnBoot });

		const auto result = cs::feature_config::UpdateTopLevelSection("preset", p);
		if (!result) {
			L->warn("SaveCoreConfig failed: {}", result.error);
		}
		return result.success;
	}

	void PresetManager::ResolveAndApplyBootPreset()
	{
		LoadCoreConfig();
		Refresh();

		if (!activeIdentity.empty()) {
			if (const auto* meta = FindByIdentity(activeIdentity)) {
				activeName = meta->name;
			}
		}

		if (autoLoadOnBoot && !activeIdentity.empty()) {
			const PresetMeta* meta = FindByIdentity(activeIdentity);
			if (meta) {
				std::string err;
				if (!Apply(*meta, err)) {
					lastError = err;
					L->warn("auto-load preset '{}' apply failed: {}", meta->name, err);
				}
			} else {
				L->warn("auto-load preset '{}' not found; unified TOML settings remain in effect",
					activeIdentity);
			}
		}

		pendingComboIdentity = activeIdentity;
	}

	bool ValidatePresetName(std::string_view a_name,
		const std::vector<PresetMeta>& a_existing,
		std::string& a_err)
	{
		if (a_name.empty()) {
			a_err = "preset name is empty";
			return false;
		}
		if (a_name.size() > 64) {
			a_err = "preset name exceeds 64 characters";
			return false;
		}
		for (char c : a_name) {
			const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
			                (c >= '0' && c <= '9') || c == '_' || c == '-';
			if (!ok) {
				a_err = "preset name contains invalid character; allowed: [A-Za-z0-9_-]";
				return false;
			}
		}
		if (REX::STR::IEQUALS(a_name, "Builtin")) {
			a_err = "'Builtin' is reserved";
			return false;
		}
		if (IsWindowsReservedName(a_name)) {
			a_err = "preset name is a reserved Windows device name";
			return false;
		}
		for (const auto& e : a_existing) {
			if (REX::STR::IEQUALS(e.name, a_name)) {
				a_err = "a preset named '" + std::string(a_name) + "' already exists";
				return false;
			}
		}
		return true;
	}
}
