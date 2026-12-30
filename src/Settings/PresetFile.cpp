#include "Settings/PresetFile.h"

#include "Settings/PresetPictures.h"
#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"
#include "World/FormKey.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <format>
#include <sstream>

namespace cs
{
	namespace
	{
		// Files keep a feature's settings beside its switch, without `settings`.
		toml::table Nest(const toml::table& a_features)
		{
			toml::table features;
			for (const auto& [name, node] : a_features) {
				const auto* values = node.as_table();
				if (!values)
					continue;
				toml::table feature, held;
				for (const auto& [key, value] : *values)
					(key.str() == "enabled" || feature_config::IsKeyedSection(name.str(), key.str()) ? feature : held).insert(key, value);
				feature.insert("settings", std::move(held));
				features.insert(name, std::move(feature));
			}
			return toml::table{ { "features", std::move(features) } };
		}

		std::optional<std::array<std::uint32_t, 3>> ParseVersion(std::string_view a_text)
		{
			std::array<std::uint32_t, 3> version{};
			for (std::size_t i = 0; i < version.size(); ++i) {
				const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), version[i]);
				if (error != std::errc{})
					return std::nullopt;
				a_text.remove_prefix(static_cast<std::size_t>(end - a_text.data()));
				if (a_text.empty())
					return version;
				if (a_text.front() != '.')
					return std::nullopt;
				a_text.remove_prefix(1);
			}
			return std::nullopt;
		}

		bool IsWindowsReservedName(std::string_view a_name)
		{
			const auto name = util::ToLowerAscii(a_name);
			if (std::ranges::contains(std::array<std::string_view, 4>{ "con", "prn", "aux", "nul" }, name))
				return true;
			return name.size() == 4 && (name.starts_with("com") || name.starts_with("lpt")) && name[3] >= '1' && name[3] <= '9';
		}
	}

	std::string MakePresetIdentity(bool a_builtin, std::string_view a_name)
	{
		return (a_builtin ? "b:" : "u:") + util::ToLowerAscii(a_name);
	}

	Preset ReadPreset(const std::filesystem::path& a_path, bool a_builtin)
	{
		Preset preset{ .name = util::PathToUtf8(a_path.stem()), .path = a_path, .builtin = a_builtin };
		preset.identity = MakePresetIdentity(a_builtin, preset.name);
		auto loaded = feature_config::LoadFile(a_path);
		if (loaded.status != feature_config::FileLoadStatus::kParsed) {
			preset.error = loaded.error.empty() ? "The file is missing." : std::move(loaded.error);
			return preset;
		}
		auto* meta = loaded.table["meta"].as_table();
		if (!meta || (*meta)["schema_version"].value<std::int64_t>() != 1) {
			preset.error = "[meta].schema_version must be 1.";
			return preset;
		}
		feature_config::Sanitize(settings::MakeSchemaView(kPresetManifest), *meta, "meta", preset.warnings);
		std::string ignored;
		settings::ParseTable(kPresetManifest, *meta, preset.manifest, ignored);
		CheckPictures(preset.manifest, preset.warnings);
		if (const auto* features = loaded.table["features"].as_table())
			preset.layer = feature_config::ReadLayer(Nest(*features), preset.warnings);
		return preset;
	}

	void AddRequiredPlugins(PresetManifest& a_manifest, const toml::table& a_features)
	{
		const auto add = [&](std::string_view a_key) {
			// A scene entry can end in "@<period>".
			const auto parsed = engine::ParseFormKey(a_key.substr(0, a_key.find('@')));
			if (!parsed)
				return;
			const auto plugin = util::ToLowerAscii(parsed->second);
			if (!std::ranges::contains(a_manifest.requiredPlugins, plugin, [](const std::string& a_name) { return util::ToLowerAscii(a_name); }))
				a_manifest.requiredPlugins.push_back(plugin);
		};
		for (const auto& [name, feature] : a_features) {
			for (const auto& [key, section] : *feature.as_table()) {
				if (!feature_config::IsKeyedSection(name.str(), key.str()))
					continue;
				for (const auto& [entry, values] : *section.as_table()) {
					add(entry.str());
					for (const auto& [field, value] : *values.as_table()) {
						if (const auto* text = value.as_string())
							add(text->get());
					}
				}
			}
		}
	}

	std::string WritePreset(std::string_view a_name, const PresetManifest& a_manifest, const toml::table& a_layer)
	{
		auto meta = settings::SerializeDelta(kPresetManifest, a_manifest, PresetManifest{ .version = {} });
		meta.insert_or_assign("name", a_name);
		meta.insert_or_assign("schema_version", 1);
		meta.insert_or_assign("created_by", "FO4CommunityShaders");
		meta.insert_or_assign("created_at", std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())));
		toml::table features;
		if (const auto* layers = a_layer["features"].as_table()) {
			for (const auto& [name, node] : *layers) {
				toml::table feature;
				for (const auto& [key, value] : *node.as_table()) {
					if (key.str() != "settings") {
						feature.insert(key, value);
						continue;
					}
					for (const auto& [setting, held] : *value.as_table())
						feature.insert(setting, held);
				}
				features.insert(name, std::move(feature));
			}
		}
		std::ostringstream output;
		output << toml::table{ { "meta", std::move(meta) }, { "features", std::move(features) } };
		return output.str();
	}

	toml::table StackPresets(const std::vector<const Preset*>& a_presets)
	{
		toml::table stack;
		for (const auto* preset : a_presets)
			feature_config::MergeLayer(stack, preset->layer);
		return stack;
	}

	VersionGap CompareVersion(std::string_view a_required, const std::array<std::uint32_t, 3>& a_installed)
	{
		const auto required = ParseVersion(a_required);
		if (!required)
			return VersionGap::kNone;
		return (*required)[0] > a_installed[0]                                     ? VersionGap::kMajor :
		       (*required)[0] == a_installed[0] && (*required)[1] > a_installed[1] ? VersionGap::kMinor :
		                                                                             VersionGap::kNone;
	}

	bool ValidatePresetName(std::string_view a_name, std::string& a_err)
	{
		if (a_name.empty() || a_name.size() > 64)
			a_err = "The name needs 1 to 64 characters.";
		else if (!std::ranges::all_of(a_name, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }))
			a_err = "The name takes only letters, digits, underscore and hyphen.";
		else if (util::ToLowerAscii(a_name) == "builtin" || IsWindowsReservedName(a_name))
			a_err = "Windows or Community Shaders reserves this name.";
		else
			return true;
		return false;
	}
}
