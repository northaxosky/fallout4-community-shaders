#pragma once

#include "Settings/SettingsSchema.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

namespace cs
{
	// What a preset's author says about it, in the file's `[meta]`.
	struct PresetManifest
	{
		std::string version = "1.0.0";
		std::string author;
		std::string description;
		std::string url;
		settings::StringList tags;
		settings::StringList requiredPlugins;
		std::string csVersion;
		settings::StringList requiredFeatures;
		// File names in the folder beside the preset file.
		std::string logo;
		std::string cover;
		settings::StringList screenshots;
	};

	inline constexpr settings::Schema kPresetManifest{
		std::tuple{
			settings::Field{ "version", "Version", &PresetManifest::version },
			settings::Field{ "author", "Author", &PresetManifest::author },
			settings::Field{ "description", "Description", &PresetManifest::description },
			settings::Field{ "url", "Web page", &PresetManifest::url }.Help("Where players find the preset, for example its Nexus page."),
			settings::StringListField{ "tags", "Tags", &PresetManifest::tags },
			settings::StringListField{ "required_plugins", "Required plugins", &PresetManifest::requiredPlugins }.Help("File names such as DLCCoast.esm. Players without them get a warning."),
			settings::Field{ "cs_version", "Made for Community Shaders", &PresetManifest::csVersion },
			settings::StringListField{ "required_features", "Required features", &PresetManifest::requiredFeatures },
			settings::Field{ "logo", "Logo", &PresetManifest::logo },
			settings::Field{ "cover", "Cover", &PresetManifest::cover },
			settings::StringListField{ "screenshots", "Screenshots", &PresetManifest::screenshots } }
	};

	struct Preset
	{
		std::string name;
		// "b:" or "u:" plus the lowercase name.
		std::string identity;
		std::filesystem::path path;
		bool builtin = false;
		PresetManifest manifest;
		// What it sets, as a feature_config layer.
		toml::table layer;
		// Why it cannot be used; empty when it can.
		std::string error;
		std::vector<std::string> warnings;
	};

	std::string MakePresetIdentity(bool a_builtin, std::string_view a_name);

	// Needs the settings store, which knows what each feature accepts.
	Preset ReadPreset(const std::filesystem::path& a_path, bool a_builtin);
	// Names every plugin that an entry's key or value points into.
	void AddRequiredPlugins(PresetManifest& a_manifest, const toml::table& a_features);
	// The file's text; a_layer holds the features to write.
	std::string WritePreset(std::string_view a_name, const PresetManifest& a_manifest, const toml::table& a_layer);

	// a_presets from lowest to highest priority; a later one wins.
	toml::table StackPresets(const std::vector<const Preset*>& a_presets);

	enum class VersionGap : std::uint8_t
	{
		kNone,
		// The preset asks for a newer minor or major version than this one.
		kMinor,
		kMajor
	};
	VersionGap CompareVersion(std::string_view a_required, const std::array<std::uint32_t, 3>& a_installed);

	// Names use 1-64 characters that are safe in a file name.
	bool ValidatePresetName(std::string_view a_name, std::string& a_err);
}
