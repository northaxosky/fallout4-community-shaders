#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/PathUtf8.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>

#include <spdlog/spdlog.h>

namespace cs::settings
{
	std::string FormatValue(const Value& a_value)
	{
		return std::visit([](const auto& value) -> std::string {
			using T = std::remove_cvref_t<decltype(value)>;
			if constexpr (std::same_as<T, Float2> || std::same_as<T, Float3> || std::same_as<T, Color4>) {
				std::string text = "[";
				for (float component : value) {
					if (text.size() > 1)
						text += ", ";
					text += FormatValue(component);
				}
				return text + "]";
			} else if constexpr (std::same_as<T, StringList>) {
				toml::array texts;
				for (const auto& text : value)
					texts.push_back(text);
				std::ostringstream output;
				output << texts;
				return output.str();
			} else if constexpr (std::same_as<T, bool> || std::same_as<T, std::string>) {
				std::ostringstream output;
				output << toml::value{ value };
				return output.str();
			} else {
				std::array<char, 64> buffer{};
				const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
				if (error != std::errc{})
					throw std::runtime_error("Cannot format settings value");
				std::string text(buffer.data(), end);
				if constexpr (std::floating_point<T>) {
					if (text.find_first_of(".eE") == std::string::npos)
						text += ".0";
				}
				return text;
			}
		},
			a_value);
	}

	void WriteValue(toml::table& a_table, std::string_view a_key, const Value& a_value)
	{
		std::visit([&](const auto& value) {
			using T = std::remove_cvref_t<decltype(value)>;
			if constexpr (std::same_as<T, Float2> || std::same_as<T, Float3> || std::same_as<T, Color4>) {
				toml::array components;
				for (float component : value)
					components.push_back(static_cast<double>(component));
				a_table.insert_or_assign(a_key, std::move(components));
			} else if constexpr (std::same_as<T, StringList>) {
				toml::array texts;
				for (const auto& text : value)
					texts.push_back(text);
				a_table.insert_or_assign(a_key, std::move(texts));
			} else if constexpr (std::same_as<T, float>) {
				a_table.insert_or_assign(a_key, static_cast<double>(value));
			} else if constexpr (std::same_as<T, std::uint64_t>) {
				a_table.insert_or_assign(a_key, static_cast<std::int64_t>(value));
			} else {
				a_table.insert_or_assign(a_key, value);
			}
		},
			a_value);
	}

	toml::table DefaultValues(const SchemaView& a_schema)
	{
		toml::table table;
		for (const auto& field : a_schema)
			WriteValue(table, field.key, field.defaultValue);
		return table;
	}
}

namespace cs::feature_config
{
	namespace
	{
		struct Store
		{
			std::mutex mutex;
			settings::Registry registry;
			std::filesystem::path path;
			toml::table root;
			std::size_t resetValues{};
		};

		Store& Config()
		{
			static Store store;
			return store;
		}

		std::string FormatKey(std::string_view a_key)
		{
			if (!a_key.empty() && std::ranges::all_of(a_key, [](char c) {
					return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
				           (c >= '0' && c <= '9') || c == '_' || c == '-';
				}))
				return std::string(a_key);
			return settings::FormatValue(std::string(a_key));
		}

		std::string FormatPath(std::span<const std::string> a_path)
		{
			std::string text;
			for (const auto& key : a_path) {
				if (!text.empty())
					text += '.';
				text += FormatKey(key);
			}
			return text;
		}

		std::string FormatNode(const toml::node& a_node)
		{
			if (const auto* table = a_node.as_table()) {
				std::string text = "{ ";
				for (const auto& [key, value] : *table) {
					if (text.size() > 2)
						text += ", ";
					text += FormatKey(key.str()) + " = " + FormatNode(value);
				}
				return text + " }";
			}
			if (const auto* array = a_node.as_array()) {
				std::string text = "[";
				for (const auto& value : *array) {
					if (text.size() > 1)
						text += ", ";
					text += FormatNode(value);
				}
				return text + "]";
			}
			std::ostringstream output;
			output << toml::toml_formatter{ a_node };
			return output.str();
		}

		template <class Table, class String>
		Table* FindTable(Table& a_root, std::span<const String> a_path)
		{
			auto* table = &a_root;
			for (const auto& key : a_path) {
				auto* node = table->get(key);
				table = node ? node->as_table() : nullptr;
				if (!table)
					return nullptr;
			}
			return table;
		}

		template <class String>
		toml::table* EnsureTablePath(toml::table& a_root, std::span<const String> a_path, std::string& a_error)
		{
			auto* current = &a_root;
			for (const auto& key : a_path) {
				auto* existing = current->get(key);
				if (existing && !existing->is_table()) {
					a_error = "Path component '" + std::string(key) + "' is not a table";
					return nullptr;
				}
				if (!existing) {
					current->insert(key, toml::table{});
					existing = current->get(key);
				}
				current = existing->as_table();
			}
			return current;
		}

		const settings::Section* FindSection(const settings::Registry& a_registry, std::span<const std::string> a_path)
		{
			const auto found = std::ranges::find_if(a_registry, [&](const auto& section) {
				return std::ranges::equal(section.path, a_path);
			});
			return found == a_registry.end() ? nullptr : &*found;
		}

		WriteResult WriteError(const std::filesystem::path& a_path, std::string_view a_detail)
		{
			return { false, "Failed to write configuration file '" + util::PathToUtf8(a_path) + "': " + std::string(a_detail) };
		}

		WriteResult WriteText(const std::filesystem::path& a_path, std::string_view a_text)
		{
			std::error_code ec;
			const auto parent = a_path.parent_path();
			if (!parent.empty()) {
				std::filesystem::create_directories(parent, ec);
				if (ec)
					return WriteError(a_path, ec.message());
			}
			std::ofstream output(a_path, std::ios::binary | std::ios::trunc);
			if (!output.is_open())
				return WriteError(a_path, "unable to open file");
			output << a_text;
			output.close();
			if (output.fail())
				return WriteError(a_path, "file write failed");
			return { .success = true };
		}

		WriteResult WriteIfChanged(const std::filesystem::path& a_path, std::string_view a_text)
		{
			std::ifstream input(a_path, std::ios::binary);
			const std::string existing{ std::istreambuf_iterator<char>{ input }, {} };
			if (!input.bad() && existing == a_text)
				return { .success = true };
			input.close();
			const auto write = WriteText(a_path, a_text);
			if (!write)
				return write;
			const auto verification = LoadFile(a_path);
			if (verification.status != FileLoadStatus::kParsed)
				return WriteError(a_path, "write verification failed: " + verification.error);
			if (verification.table != toml::parse(a_text))
				return WriteError(a_path, "written configuration did not read back as expected");
			return { .success = true };
		}

		bool MutateSection(
			toml::table& a_root, const settings::Registry& a_registry,
			const settings::Section& a_section, const toml::table& a_value, SectionWrite a_mode, std::string& a_error)
		{
			auto* table = EnsureTablePath(a_root, std::span{ a_section.path }, a_error);
			if (!table)
				return false;
			if (a_section.openMap) {
				*table = a_value;
				return true;
			}
			for (const auto& field : a_section.fields) {
				if (a_mode == SectionWrite::kMerge && !a_value.contains(field.key))
					continue;
				table->erase(field.key);
				if (const auto* value = a_value.get(field.key)) {
					const auto typed = field.read(*value);
					if (!typed) {
						a_error = typed.error();
						return false;
					}
					if (*typed != field.defaultValue)
						table->insert(field.key, *value);
				}
			}
			for (const auto& child : a_registry) {
				if (child.path.size() != a_section.path.size() + 1 ||
					!std::equal(a_section.path.begin(), a_section.path.end(), child.path.begin()))
					continue;
				if (const auto* value = a_value[child.path.back()].as_table()) {
					if (!MutateSection(a_root, a_registry, child, *value, a_mode, a_error))
						return false;
				}
			}
			return true;
		}
	}

	std::string RenderDocument(const settings::Registry& a_registry, const toml::table& a_root)
	{
		std::string output = "# FO4 Community Shaders settings. Uncomment a line to change it; the in-game menu writes this file.\n";
		for (const auto& section : a_registry) {
			const auto* table = FindTable(a_root, std::span{ section.path });
			output += "\n[" + FormatPath(section.path) + "]\n";
			if (!section.description.empty())
				output += "# " + section.description + "\n";
			if (table && section.openMap) {
				for (const auto& [key, value] : *table) {
					if (std::ranges::find(section.fields, key.str(), &settings::FieldView::key) == section.fields.end())
						output += FormatKey(key.str()) + " = " + FormatNode(value) + "\n";
				}
			}
			for (const auto& field : section.fields) {
				if (!field.description.empty()) {
					output += "# " + field.description;
					if (field.timing != settings::ApplyTiming::kImmediate)
						output += " (restart required)";
					output += '\n';
				}
				const auto* value = table ? table->get(field.key) : nullptr;
				if (const auto typed = value ? field.read(*value) : std::unexpected(std::string{})) {
					output += FormatKey(field.key) + " = " + settings::FormatValue(*typed) + "\n";
				} else {
					output += "# " + FormatKey(field.key) + " = " + settings::FormatValue(field.defaultValue) + "\n";
				}
			}
		}
		return output;
	}

	std::size_t Sanitize(const settings::SchemaView& a_schema, toml::table& a_table, std::string_view a_path,
		std::vector<std::string>& a_warnings)
	{
		std::size_t reset = 0;
		for (const auto& field : a_schema) {
			const auto* node = a_table.get(field.key);
			if (!node)
				continue;
			if (const auto value = field.read(*node); !value) {
				a_warnings.push_back(std::string(a_path) + "." + value.error() + " (was " + FormatNode(*node) + "); ignoring");
				a_table.erase(field.key);
				++reset;
			}
		}
		return reset;
	}

	FileLoadResult LoadFile(const std::filesystem::path& a_path)
	{
		const auto ioError = [&](std::string_view detail) -> FileLoadResult {
			return { FileLoadStatus::kIoError, {}, "Failed to read configuration file '" + util::PathToUtf8(a_path) + "': " + std::string(detail) };
		};
		std::error_code ec;
		const bool exists = std::filesystem::exists(a_path, ec);
		if (ec)
			return ioError(ec.message());
		if (!exists)
			return {};
		if (!std::filesystem::is_regular_file(a_path, ec))
			return ioError(ec ? ec.message() : "path is not a regular file");
		std::ifstream input(a_path, std::ios::binary);
		if (!input.is_open())
			return ioError("unable to open file");
		std::string contents;
		std::array<char, 4096> buffer{};
		while (true) {
			input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
			contents.append(buffer.data(), static_cast<std::size_t>(input.gcount()));
			if (input.bad())
				return ioError("stream read failed");
			if (input.eof())
				break;
			if (input.fail())
				return ioError("stream read failed before end of file");
		}
		try {
			return { FileLoadStatus::kParsed, toml::parse(contents, util::PathToUtf8(a_path)), {} };
		} catch (const toml::parse_error& error) {
			return { FileLoadStatus::kParseError, {},
				"Failed to parse configuration file '" + util::PathToUtf8(a_path) + "': " + std::string(error.description()) };
		}
	}

	RefreshResult Initialize(settings::Registry a_registry)
	{
		return InitializeAt(kConfigPath, std::move(a_registry));
	}

	namespace
	{
		std::string UnknownKeyWarning(std::string_view a_path)
		{
			return "Unknown configuration key or section '" + std::string(a_path) + "'; ignoring";
		}

		void CollectUnknownConfigurationWarnings(
			const toml::table& a_table,
			const settings::Registry& a_registry,
			std::vector<std::string>& a_path,
			std::vector<std::string>& a_warnings)
		{
			const auto* section = FindSection(a_registry, a_path);
			if (section && section->openMap)
				return;
			for (const auto& [key, value] : a_table) {
				if (section &&
					std::ranges::find(section->fields, key.str(), &settings::FieldView::key) != section->fields.end())
					continue;
				a_path.emplace_back(key.str());
				const bool knownSection = std::ranges::any_of(a_registry, [&](const auto& candidate) {
					return candidate.path.size() >= a_path.size() &&
					       std::equal(a_path.begin(), a_path.end(), candidate.path.begin());
				});
				if (!knownSection) {
					a_warnings.push_back(UnknownKeyWarning(FormatPath(a_path)));
				} else if (const auto* table = value.as_table()) {
					CollectUnknownConfigurationWarnings(*table, a_registry, a_path, a_warnings);
				} else {
					a_warnings.push_back("Configuration section '" + FormatPath(a_path) + "' must be a table; using defaults");
				}
				a_path.pop_back();
			}
		}

		struct Normalized
		{
			toml::table root;
			std::string document;
			std::vector<std::string> warnings;
			std::size_t resetValues{};
		};

		// The canonical document: registered keys only, each value readable.
		Normalized Normalize(const settings::Registry& a_registry, toml::table a_loaded)
		{
			Normalized result;
			std::vector<std::string> path;
			CollectUnknownConfigurationWarnings(a_loaded, a_registry, path, result.warnings);
			for (const auto& section : a_registry) {
				auto* table = FindTable(a_loaded, std::span{ section.path });
				if (!table)
					continue;
				const auto sectionPath = FormatPath(section.path);
				result.resetValues += Sanitize(section.fields, *table, sectionPath, result.warnings);
				if (section.entry.empty())
					continue;
				for (auto it = table->begin(); it != table->end();) {
					const auto entryPath = sectionPath + "." + FormatKey(it->first.str());
					if (auto* entry = it->second.as_table()) {
						for (auto key = entry->begin(); key != entry->end();) {
							if (std::ranges::find(section.entry, key->first.str(), &settings::FieldView::key) != section.entry.end()) {
								++key;
								continue;
							}
							result.warnings.push_back(UnknownKeyWarning(entryPath + "." + FormatKey(key->first.str())));
							key = entry->erase(key);
						}
						result.resetValues += Sanitize(section.entry, *entry, entryPath, result.warnings);
						++it;
					} else {
						result.warnings.push_back(entryPath + ": expected a table (was " + FormatNode(it->second) + "); ignoring");
						it = table->erase(it);
						++result.resetValues;
					}
				}
			}
			result.document = RenderDocument(a_registry, a_loaded);
			result.root = toml::parse(result.document);
			return result;
		}

		// A reload keeps the stored settings when the read fails.
		RefreshResult Install(const std::filesystem::path& a_path, settings::Registry a_registry, const FileLoadResult& loaded, bool a_keepOnFailure)
		{
			auto& store = Config();
			std::scoped_lock lock(store.mutex);
			if (a_keepOnFailure && (loaded.status == FileLoadStatus::kParseError || loaded.status == FileLoadStatus::kIoError))
				return { store.root, loaded.status, loaded.error, {} };
			store.registry = std::move(a_registry);
			store.path = a_path;
			auto normalized = Normalize(store.registry, loaded.table);
			store.root = std::move(normalized.root);
			store.resetValues = normalized.resetValues;
			std::string error = loaded.error;
			if (loaded.status == FileLoadStatus::kMissing || loaded.status == FileLoadStatus::kParsed) {
				const auto written = WriteIfChanged(a_path, normalized.document);
				error = written.error;
			}
			return { store.root, loaded.status, std::move(error), std::move(normalized.warnings) };
		}
	}

	RefreshResult InitializeAt(const std::filesystem::path& a_path, settings::Registry a_registry)
	{
		return Install(a_path, std::move(a_registry), LoadFile(a_path), false);
	}

	RefreshResult Reload()
	{
		auto& store = Config();
		std::filesystem::path path;
		settings::Registry registry;
		{
			std::scoped_lock lock(store.mutex);
			path = store.path;
			registry = store.registry;
		}
		if (path.empty())
			return { GetRoot(), FileLoadStatus::kMissing, "settings store has not been initialized" };
		return Install(path, std::move(registry), LoadFile(path), true);
	}

	toml::table GetRoot()
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		return store.root;
	}

	std::optional<toml::table> GetFeature(std::string_view a_key)
	{
		const auto root = GetRoot();
		if (const auto* feature = root["features"][a_key].as_table())
			return *feature;
		return std::nullopt;
	}

	bool LoadsAtStartup(std::string_view a_key)
	{
		const auto feature = GetFeature(a_key);
		return ParseActivation(a_key, feature ? *feature : toml::table{});
	}

	std::size_t ResetValueCount()
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		return store.resetValues;
	}

	WriteResult UpdateOwnedSettings(
		std::span<const std::string_view> a_path, const toml::table& a_value, SectionWrite a_mode)
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		if (store.path.empty())
			return WriteError(store.path, "settings store has not been initialized");
		const std::vector<std::string> path(a_path.begin(), a_path.end());
		const auto* section = FindSection(store.registry, path);
		if (!section)
			return WriteError(store.path, "unregistered settings section");
		// Merge onto the file so later hand edits survive.
		const auto loaded = LoadFile(store.path);
		if (loaded.status == FileLoadStatus::kParseError || loaded.status == FileLoadStatus::kIoError)
			return WriteError(store.path, "refusing to overwrite an unreadable file: " + loaded.error);
		auto candidate = store.root;
		if (loaded.status == FileLoadStatus::kParsed) {
			auto normalized = Normalize(store.registry, loaded.table);
			// Hand edits since the last load surface here, not at the next boot.
			for (const auto& warning : normalized.warnings)
				spdlog::default_logger_raw()->warn("{}", warning);
			candidate = std::move(normalized.root);
		}
		std::string error;
		if (!MutateSection(candidate, store.registry, *section, a_value, a_mode, error))
			return WriteError(store.path, error);
		const auto document = RenderDocument(store.registry, candidate);
		const auto written = WriteIfChanged(store.path, document);
		if (written)
			store.root = toml::parse(document);
		return written;
	}

	WriteResult UpdateFeatureLoad(std::string_view a_featureKey, bool a_load)
	{
		const std::array path{ std::string_view("features"), a_featureKey };
		return UpdateOwnedSettings(path, toml::table{ { "load", a_load } }, SectionWrite::kMerge);
	}

	WriteResult UpdateFeatureEnabled(std::string_view a_featureKey, bool a_enabled)
	{
		const std::array path{ std::string_view("features"), a_featureKey };
		return UpdateOwnedSettings(path, toml::table{ { "enabled", a_enabled } }, SectionWrite::kMerge);
	}

	WriteResult UpdateTopLevelSection(std::string_view a_section, const toml::table& a_value, SectionWrite a_mode)
	{
		const std::array path{ a_section };
		return UpdateOwnedSettings(path, a_value, a_mode);
	}

	ShaderOwnershipConfig DefaultShaderOwnership()
	{
		ShaderOwnershipConfig config;
		config.enableShaders = settings::core::ShaderOwnership{}.enableShaders;
		for (const auto& target : engine::GetShaderInjectionTargets())
			config.targets[target.id] = settings::core::ShaderTarget{}.enabled;
		return config;
	}

	ShaderOwnershipParseResult ParseShaderOwnership(const toml::table& a_root, const ShaderOwnershipConfig& a_base)
	{
		ShaderOwnershipParseResult result{ .config = a_base };
		const auto* ownershipNode = a_root.get("shader_ownership");
		if (!ownershipNode)
			return result;
		const auto fail = [&](std::string error) {
			result.valid = false;
			result.config = {};
			result.error = std::move(error);
			return result;
		};
		const auto* ownership = ownershipNode->as_table();
		if (!ownership)
			return fail("shader_ownership must be a table");
		settings::core::ShaderOwnership parsed{ .enableShaders = a_base.enableShaders };
		if (std::string error; !settings::ParseTable(settings::core::kShaderOwnership, *ownership, parsed, error))
			return fail("shader_ownership." + error);
		result.config.enableShaders = parsed.enableShaders;
		const auto* targetsNode = ownership->get("targets");
		if (!targetsNode)
			return result;
		const auto* targets = targetsNode->as_table();
		if (!targets)
			return fail("shader_ownership.targets must be a table");
		for (const auto& [key, node] : *targets) {
			const auto* target = engine::FindShaderInjectionTarget(key.str());
			if (!target)
				return fail("shader_ownership.targets contains unknown target '" + std::string(key.str()) + "'");
			settings::core::ShaderTarget value{ .enabled = a_base.targets[target->id] };
			if (std::string error; !settings::ParseTable(settings::core::ShaderTargetSchema(target->name), *targets, value, error))
				return fail("shader_ownership.targets." + error);
			result.config.targets[target->id] = value.enabled;
		}
		return result;
	}

	ScalarReadStatus ReadBool(const toml::table& a_table, std::string_view a_key, bool& a_value)
	{
		const auto* node = a_table.get(a_key);
		if (!node)
			return ScalarReadStatus::kMissing;
		if (!node->is_boolean())
			return ScalarReadStatus::kWrongType;
		a_value = node->as_boolean()->get();
		return ScalarReadStatus::kValid;
	}

	ScalarReadStatus ReadSignedInteger(
		const toml::table& a_table, std::string_view a_key, std::int64_t& a_value, std::int64_t a_min, std::int64_t a_max)
	{
		const auto* node = a_table.get(a_key);
		if (!node)
			return ScalarReadStatus::kMissing;
		if (!node->is_integer())
			return ScalarReadStatus::kWrongType;
		const auto value = node->as_integer()->get();
		if (value < a_min || value > a_max)
			return ScalarReadStatus::kOutOfRange;
		a_value = value;
		return ScalarReadStatus::kValid;
	}

	ScalarReadStatus ReadUnsignedInteger(
		const toml::table& a_table, std::string_view a_key, std::uint64_t& a_value, std::uint64_t a_min, std::uint64_t a_max)
	{
		const auto* node = a_table.get(a_key);
		if (!node)
			return ScalarReadStatus::kMissing;
		if (!node->is_integer())
			return ScalarReadStatus::kWrongType;
		const auto value = node->as_integer()->get();
		if (value < 0)
			return ScalarReadStatus::kOutOfRange;
		const auto unsignedValue = static_cast<std::uint64_t>(value);
		if (unsignedValue < a_min || unsignedValue > a_max)
			return ScalarReadStatus::kOutOfRange;
		a_value = unsignedValue;
		return ScalarReadStatus::kValid;
	}

	ScalarReadStatus ReadFloat(
		const toml::table& a_table, std::string_view a_key, float& a_value, float a_min, float a_max)
	{
		const auto* node = a_table.get(a_key);
		if (!node)
			return ScalarReadStatus::kMissing;
		return ReadFloat(*node, a_value, a_min, a_max);
	}

	ScalarReadStatus ReadFloat(const toml::node& a_node, float& a_value, float a_min, float a_max)
	{
		if (!a_node.is_floating_point() && !a_node.is_integer())
			return ScalarReadStatus::kWrongType;
		const double value = a_node.is_floating_point() ?
		                         a_node.as_floating_point()->get() :
		                         static_cast<double>(a_node.as_integer()->get());
		if (!std::isfinite(value))
			return ScalarReadStatus::kInvalidValue;
		const auto floatValue = static_cast<float>(value);
		if (!std::isfinite(floatValue) || floatValue < a_min || floatValue > a_max)
			return ScalarReadStatus::kOutOfRange;
		a_value = floatValue;
		return ScalarReadStatus::kValid;
	}

	ScalarReadStatus ReadDouble(
		const toml::table& a_table, std::string_view a_key, double& a_value, double a_min, double a_max)
	{
		const auto* node = a_table.get(a_key);
		if (!node)
			return ScalarReadStatus::kMissing;
		if (!node->is_floating_point() && !node->is_integer())
			return ScalarReadStatus::kWrongType;
		const double value = node->is_floating_point() ?
		                         node->as_floating_point()->get() :
		                         static_cast<double>(node->as_integer()->get());
		if (!std::isfinite(value))
			return ScalarReadStatus::kInvalidValue;
		if (value < a_min || value > a_max)
			return ScalarReadStatus::kOutOfRange;
		a_value = value;
		return ScalarReadStatus::kValid;
	}

	ScalarReadStatus ReadString(const toml::table& a_table, std::string_view a_key, std::string& a_value)
	{
		const auto* node = a_table.get(a_key);
		if (!node)
			return ScalarReadStatus::kMissing;
		if (!node->is_string())
			return ScalarReadStatus::kWrongType;
		a_value = node->as_string()->get();
		return ScalarReadStatus::kValid;
	}

	bool ParseActivation(std::string_view a_key, const toml::table& a_feature)
	{
		if (const auto load = a_feature["load"].value<bool>())
			return *load;
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		const std::array<std::string, 2> path{ "features", std::string(a_key) };
		const auto* section = FindSection(store.registry, path);
		if (!section)
			return false;
		const auto field = std::ranges::find(section->fields, "load", &settings::FieldView::key);
		return field != section->fields.end() && std::get<bool>(field->defaultValue);
	}
}
