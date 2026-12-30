#pragma once

#include "Render/ShaderInjectionTargets.h"
#include "Settings/SettingsMetadata.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <string_view>

#include <toml++/toml.hpp>

namespace cs::feature_config
{
	inline constexpr char kConfigPath[] =
		"Data\\F4SE\\Plugins\\FO4CommunityShaders\\FO4CommunityShaders.toml";

	enum class FileLoadStatus
	{
		kMissing,
		kParsed,
		kParseError,
		kIoError
	};

	struct FileLoadResult
	{
		FileLoadStatus status{ FileLoadStatus::kMissing };
		toml::table table;
		std::string error;
	};

	FileLoadResult LoadFile(const std::filesystem::path& a_path);

	struct RefreshResult
	{
		toml::table root;
		FileLoadStatus status{ FileLoadStatus::kMissing };
		std::string error;
		std::vector<std::string> warnings;
	};

	// Erases values their field cannot read, warning for each; returns the count.
	std::size_t Sanitize(const settings::SchemaView& a_schema, toml::table& a_table, std::string_view a_path,
		std::vector<std::string>& a_warnings);
	std::string RenderDocument(const settings::Registry& a_registry, const toml::table& a_root);
	RefreshResult Initialize(settings::Registry a_registry);
	RefreshResult InitializeAt(const std::filesystem::path& a_path, settings::Registry a_registry);
	// A parse or I/O failure leaves the stored settings untouched.
	RefreshResult Reload();
	toml::table GetRoot();
	std::optional<toml::table> GetFeature(std::string_view a_key);

	// A section of [features.X] whose entries are keyed by a form or place.
	bool IsKeyedSection(std::string_view a_feature, std::string_view a_name);

	// The enabled presets; the file keeps only what differs from them.
	void SetBase(toml::table a_base);
	std::optional<toml::table> GetBaseFeature(std::string_view a_key);
	// Keeps the registered settings that apply live; warns for the rest.
	toml::table ReadLayer(toml::table a_document, std::vector<std::string>& a_warnings);
	// Lays a_over on a_layer; an entry replaces the one with its key or merges.
	void MergeLayer(toml::table& a_layer, const toml::table& a_over);

	// Settings that two layers hold different values for.
	struct Overlap
	{
		std::vector<std::string> features;
		std::size_t settings{};
	};
	Overlap Compare(const toml::table& a_first, const toml::table& a_second);
	// The player's own values against a layer.
	Overlap CompareEdits(const toml::table& a_layer);
	// The TOML load flag, which may differ from what this session loaded.
	bool LoadsAtStartup(std::string_view a_key);
	// Values the last Initialize or Reload reset to their defaults.
	std::size_t ResetValueCount();

	struct ShaderOwnershipTargets
	{
		std::array<bool,
			static_cast<std::size_t>(engine::ShaderInjectionTarget::kCount)>
			enabled{};

		bool& operator[](engine::ShaderInjectionTarget a_target) noexcept
		{
			return enabled[static_cast<std::size_t>(a_target)];
		}

		bool operator[](engine::ShaderInjectionTarget a_target) const noexcept
		{
			return enabled[static_cast<std::size_t>(a_target)];
		}

		bool operator==(const ShaderOwnershipTargets&) const = default;
	};

	struct ShaderOwnershipConfig
	{
		bool enableShaders{ false };
		ShaderOwnershipTargets targets;

		bool operator==(const ShaderOwnershipConfig&) const = default;
	};

	struct ShaderOwnershipParseResult
	{
		ShaderOwnershipConfig config;
		bool valid{ true };
		std::string error;
	};

	ShaderOwnershipConfig DefaultShaderOwnership();
	// Invalid or missing values use a_base; error names an invalid one.
	ShaderOwnershipParseResult ParseShaderOwnership(const toml::table& a_root, const ShaderOwnershipConfig& a_base = DefaultShaderOwnership());

	struct WriteResult
	{
		bool success{ false };
		std::string error;

		explicit operator bool() const noexcept { return success; }
	};

	// kMerge leaves fields the value omits alone; kReplace resets them.
	enum class SectionWrite
	{
		kReplace,
		kMerge
	};

	// Merges onto the file as it is on disk; refuses when it does not parse.
	WriteResult UpdateOwnedSettings(
		std::span<const std::string_view> a_path,
		const toml::table& a_value,
		SectionWrite a_mode = SectionWrite::kReplace);
	// Drops the player's values for everything a_layer sets.
	WriteResult DropEdits(const toml::table& a_layer);
	// Drops the player's values that the enabled presets give anyway.
	WriteResult DropBaseEdits();
	// Puts a table from GetFeature back; the load flag stays as it is.
	WriteResult RestoreFeature(std::string_view a_key, toml::table a_stored);
	WriteResult UpdateFeatureLoad(std::string_view a_featureKey, bool a_load);
	WriteResult UpdateFeatureEnabled(std::string_view a_featureKey, bool a_enabled);
	WriteResult UpdateTopLevelSection(
		std::string_view a_section,
		const toml::table& a_value,
		SectionWrite a_mode = SectionWrite::kReplace);

	enum class ScalarReadStatus
	{
		kMissing,
		kValid,
		kWrongType,
		kInvalidValue,
		kOutOfRange
	};

	ScalarReadStatus ReadBool(const toml::table& a_table, std::string_view a_key, bool& a_value);
	ScalarReadStatus ReadSignedInteger(
		const toml::table& a_table,
		std::string_view a_key,
		std::int64_t& a_value,
		std::int64_t a_min = std::numeric_limits<std::int64_t>::min(),
		std::int64_t a_max = std::numeric_limits<std::int64_t>::max());
	ScalarReadStatus ReadUnsignedInteger(
		const toml::table& a_table,
		std::string_view a_key,
		std::uint64_t& a_value,
		std::uint64_t a_min = std::numeric_limits<std::uint64_t>::min(),
		std::uint64_t a_max = std::numeric_limits<std::uint64_t>::max());
	ScalarReadStatus ReadFloat(
		const toml::table& a_table,
		std::string_view a_key,
		float& a_value,
		float a_min = std::numeric_limits<float>::lowest(),
		float a_max = std::numeric_limits<float>::max());
	ScalarReadStatus ReadFloat(
		const toml::node& a_node,
		float& a_value,
		float a_min = std::numeric_limits<float>::lowest(),
		float a_max = std::numeric_limits<float>::max());
	ScalarReadStatus ReadDouble(
		const toml::table& a_table,
		std::string_view a_key,
		double& a_value,
		double a_min = std::numeric_limits<double>::lowest(),
		double a_max = std::numeric_limits<double>::max());
	ScalarReadStatus ReadString(const toml::table& a_table, std::string_view a_key, std::string& a_value);

	// A missing load key takes the feature's registered default.
	bool ParseActivation(std::string_view a_key, const toml::table& a_feature);
}
