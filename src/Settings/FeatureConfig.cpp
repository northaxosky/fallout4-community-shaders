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
			if constexpr (FloatArray<T>) {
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
			if constexpr (FloatArray<T>) {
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
			toml::table base;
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

		// The value a setting has without the player's: the base's or the default.
		settings::Value BaseValue(const toml::table& a_base, const settings::Section& a_section, const settings::FieldView& a_field)
		{
			const auto* table = FindTable(a_base, std::span{ a_section.path });
			const auto* node = table ? table->get(a_field.key) : nullptr;
			const auto value = node ? a_field.read(*node) : std::unexpected(std::string{});
			return value ? *value : a_field.defaultValue;
		}

		bool IsSame(const toml::node& a_first, const toml::node& a_second)
		{
			return a_first.visit([&](const auto& a_held) {
				const auto* other = a_second.as<std::remove_cvref_t<decltype(a_held)>>();
				return other && *other == a_held;
			});
		}

		bool MergesRows(const settings::Registry& a_registry, std::string_view a_feature, std::string_view a_section)
		{
			const std::array<std::string, 3> path{ "features", std::string(a_feature), std::string(a_section) };
			const auto* section = FindSection(a_registry, path);
			return section && section->mergeRows;
		}

		// a_visit(feature, table in a_first, key, equal).
		// An entry is one key, unless its section merges rows.
		template <class Table, class Visit>
		void ForEachShared(const settings::Registry& a_registry, Table& a_first, const toml::table& a_second, Visit&& a_visit)
		{
			auto* first = a_first["features"].as_table();
			const auto* second = a_second["features"].as_table();
			if (!first || !second)
				return;
			for (const auto& [feature, node] : *second) {
				const auto* theirs = node.as_table();
				auto* own = first->template get_as<toml::table>(feature);
				if (!theirs || !own)
					continue;
				const auto visit = [&](Table& a_own, std::string_view a_key, const toml::node& a_value) {
					if (const auto* value = a_own.get(a_key))
						a_visit(feature.str(), a_own, a_key, IsSame(*value, a_value));
				};
				for (const auto& [key, value] : *theirs) {
					const auto* section = value.as_table();
					if (!section) {
						visit(*own, key.str(), value);
					} else if (auto* ownSection = own->template get_as<toml::table>(key)) {
						const bool merges = MergesRows(a_registry, feature.str(), key.str());
						for (const auto& [name, held] : *section) {
							const auto* rows = merges ? held.as_table() : nullptr;
							auto* ownRows = rows ? ownSection->template get_as<toml::table>(name) : nullptr;
							if (!ownRows) {
								visit(*ownSection, name.str(), held);
								continue;
							}
							for (const auto& [row, rowValue] : *rows)
								visit(*ownRows, row.str(), rowValue);
						}
					}
				}
			}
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
			toml::table& a_root, const settings::Registry& a_registry, const toml::table& a_base,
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
					if (*typed != BaseValue(a_base, a_section, field))
						table->insert(field.key, *value);
				}
			}
			for (const auto& child : a_registry) {
				if (child.path.size() != a_section.path.size() + 1 ||
					!std::equal(a_section.path.begin(), a_section.path.end(), child.path.begin()))
					continue;
				if (const auto* value = a_value[child.path.back()].as_table()) {
					if (!MutateSection(a_root, a_registry, a_base, child, *value, a_mode, a_error))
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
			if (table && section.mergeRows) {
				for (const auto& [key, value] : *table) {
					const auto* entry = value.as_table();
					if (!entry || entry->empty())
						continue;
					output += "\n[" + FormatPath(section.path) + "." + FormatKey(key.str()) + "]\n";
					for (const auto& field : section.entry) {
						const auto* row = entry->get(field.key);
						if (const auto typed = row ? field.read(*row) : std::unexpected(std::string{}))
							output += FormatKey(field.key) + " = " + settings::FormatValue(*typed) + "\n";
					}
				}
			} else if (table && section.openMap) {
				for (const auto& [key, value] : *table) {
					if (std::ranges::find(section.fields, key.str(), &settings::FieldView::key) == section.fields.end())
						output += FormatKey(key.str()) + " = " + FormatNode(value) + "\n";
				}
			}
			for (const auto& field : section.fields) {
				if (field.retired && !(table && table->contains(field.key)))
					continue;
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

		// Layers match scene entries by name, so each needs a single spelling.
		void RenameEntries(const settings::Section& a_section, toml::table& a_table)
		{
			toml::table renamed;
			for (const auto& [name, entry] : a_table) {
				auto canonical = a_section.entryName(name.str());
				const bool taken = canonical != name.str() && (a_table.contains(canonical) || renamed.contains(canonical));
				renamed.insert(canonical.empty() || taken ? std::string(name.str()) : canonical, entry);
			}
			a_table = std::move(renamed);
		}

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
				if (section.entryName)
					RenameEntries(section, *table);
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
			if (!a_keepOnFailure)
				store.base.clear();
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

	bool IsKeyedSection(std::string_view a_feature, std::string_view a_name)
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		const std::array<std::string, 3> path{ "features", std::string(a_feature), std::string(a_name) };
		const auto* section = FindSection(store.registry, path);
		return section && !section->entry.empty();
	}

	void SetBase(toml::table a_base)
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		store.base = std::move(a_base);
	}

	std::optional<toml::table> GetBaseFeature(std::string_view a_key)
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		if (const auto* feature = store.base["features"][a_key].as_table())
			return *feature;
		return std::nullopt;
	}

	toml::table ReadLayer(toml::table a_document, std::vector<std::string>& a_warnings)
	{
		settings::Registry registry;
		{
			auto& store = Config();
			std::scoped_lock lock(store.mutex);
			registry = store.registry;
		}
		for (const auto& section : registry) {
			auto* table = FindTable(a_document, std::span{ section.path });
			if (!table)
				continue;
			for (const auto& field : section.fields) {
				if (field.timing != settings::ApplyTiming::kImmediate && table->erase(field.key))
					a_warnings.push_back(FormatPath(section.path) + "." + field.key + ": applies only at a restart; ignoring");
			}
		}
		auto normalized = Normalize(registry, std::move(a_document));
		a_warnings.insert(a_warnings.end(), normalized.warnings.begin(), normalized.warnings.end());
		// The document renders every section, set or not.
		const auto dropEmpty = [](toml::table& a_table) {
			for (auto it = a_table.begin(); it != a_table.end();) {
				const auto* child = it->second.as_table();
				it = child && child->empty() ? a_table.erase(it) : std::next(it);
			}
		};
		toml::table layer;
		if (auto* features = normalized.root["features"].as_table()) {
			for (auto&& [key, node] : *features) {
				if (auto* feature = node.as_table())
					dropEmpty(*feature);
			}
			dropEmpty(*features);
			layer.insert("features", std::move(*features));
		}
		return layer;
	}

	void MergeLayer(toml::table& a_layer, const toml::table& a_over)
	{
		const auto* over = a_over["features"].as_table();
		if (!over)
			return;
		const auto child = [](toml::table& a_table, std::string_view a_key) -> toml::table& {
			return *a_table.emplace<toml::table>(a_key).first->second.as_table();
		};
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		auto& features = child(a_layer, "features");
		for (const auto& [name, node] : *over) {
			const auto* values = node.as_table();
			if (!values)
				continue;
			auto& feature = child(features, name.str());
			for (const auto& [key, value] : *values) {
				if (const auto* section = value.as_table()) {
					auto& target = child(feature, key.str());
					const bool merges = MergesRows(store.registry, name.str(), key.str());
					for (const auto& [entry, held] : *section) {
						const auto* rows = merges ? held.as_table() : nullptr;
						auto* below = rows ? target.get_as<toml::table>(entry) : nullptr;
						if (!below) {
							target.insert_or_assign(entry, held);
							continue;
						}
						for (const auto& [row, rowValue] : *rows)
							below->insert_or_assign(row, rowValue);
					}
				} else {
					feature.insert_or_assign(key, value);
				}
			}
		}
	}

	namespace
	{
		Overlap CompareLayers(const settings::Registry& a_registry, const toml::table& a_first, const toml::table& a_second)
		{
			Overlap result;
			ForEachShared(a_registry, a_first, a_second, [&](std::string_view a_feature, const toml::table&, std::string_view, bool a_same) {
				if (a_same)
					return;
				++result.settings;
				if (result.features.empty() || result.features.back() != a_feature)
					result.features.emplace_back(a_feature);
			});
			return result;
		}
	}

	Overlap Compare(const toml::table& a_first, const toml::table& a_second)
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		return CompareLayers(store.registry, a_first, a_second);
	}

	Overlap CompareEdits(const toml::table& a_layer)
	{
		auto& store = Config();
		std::scoped_lock lock(store.mutex);
		return CompareLayers(store.registry, store.root, a_layer);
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

	namespace
	{
		// a_edit changes the document as it is on disk, so later hand edits survive.
		template <class Edit>
		WriteResult EditDocument(Edit&& a_edit)
		{
			auto& store = Config();
			std::scoped_lock lock(store.mutex);
			if (store.path.empty())
				return WriteError(store.path, "settings store has not been initialized");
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
			if (!a_edit(store, candidate, error))
				return WriteError(store.path, error);
			const auto document = RenderDocument(store.registry, candidate);
			const auto written = WriteIfChanged(store.path, document);
			if (written)
				store.root = toml::parse(document);
			return written;
		}
	}

	WriteResult UpdateOwnedSettings(
		std::span<const std::string_view> a_path, const toml::table& a_value, SectionWrite a_mode)
	{
		return EditDocument([&](const Store& a_store, toml::table& a_root, std::string& a_error) {
			const std::vector<std::string> path(a_path.begin(), a_path.end());
			const auto* section = FindSection(a_store.registry, path);
			if (!section) {
				a_error = "unregistered settings section";
				return false;
			}
			return MutateSection(a_root, a_store.registry, a_store.base, *section, a_value, a_mode, a_error);
		});
	}

	WriteResult DropEdits(const toml::table& a_layer)
	{
		return EditDocument([&](const Store& a_store, toml::table& a_root, std::string&) {
			ForEachShared(a_store.registry, a_root, a_layer, [](std::string_view, toml::table& a_table, std::string_view a_key, bool) { a_table.erase(a_key); });
			return true;
		});
	}

	WriteResult DropBaseEdits()
	{
		return EditDocument([](const Store& a_store, toml::table& a_root, std::string&) {
			ForEachShared(a_store.registry, a_root, a_store.base, [](std::string_view, toml::table& a_table, std::string_view a_key, bool a_same) {
				if (a_same)
					a_table.erase(a_key);
			});
			return true;
		});
	}

	WriteResult RestoreFeature(std::string_view a_key, toml::table a_stored)
	{
		return EditDocument([&](const Store&, toml::table& a_root, std::string& a_error) {
			auto* feature = a_root["features"][a_key].as_table();
			if (!feature) {
				a_error = "unregistered settings section";
				return false;
			}
			a_stored.erase("load");
			if (const auto load = (*feature)["load"].value<bool>())
				a_stored.insert("load", *load);
			*feature = std::move(a_stored);
			return true;
		});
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
