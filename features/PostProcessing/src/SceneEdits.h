#pragma once

#include "SceneLayers.h"

#include <fstream>
#include <set>

namespace cs::features::post_processing
{
	// The editor owns a separate document. Never reformat a mod's file or the user's Scenes.toml.
	class SceneEdits
	{
	public:
		using Address = std::vector<std::string>;

		static const settings::SchemaView& Fields()
		{
			static const auto fields = settings::MakeSchemaView(kSchema);
			return fields;
		}

		static toml::table Read(const std::filesystem::path& directory)
		{
			const auto path = directory / "Editor.toml";
			return std::filesystem::exists(path) ? toml::parse_file(path.string()) : toml::table{};
		}

		static const toml::table* Find(const toml::table& doc, const Address& address)
		{
			const auto* node = &doc;
			for (const auto& part : address) {
				node = (*node)[part].as_table();
				if (!node)
					return nullptr;
			}
			return node;
		}

		static bool Numeric(const settings::Value& value)
		{
			return std::visit([]<class T>(const T&) { return std::same_as<T, float> || settings::FloatArray<T>; }, value);
		}

		static bool Continuous(const Address& address)
		{
			return !address.empty() && (address.front() == "time" || address.front() == "weather" || address.size() == 3);
		}

		static bool Paused(const toml::table* table, std::string_view key)
		{
			return table && (*table)["paused"][key].value_or(false);
		}

		static void Pause(const std::filesystem::path& directory, const toml::table& original,
			const Address& address, std::string_view key, bool pause)
		{
			Edit(directory, original, address, [&](toml::table& table) { SetPaused(table, key, pause); });
		}

		struct Counts
		{
			unsigned copied{}, conflicts{}, incompatible{};
		};

		// A null output previews the same selection and conflict rules used to paste.
		static Counts Transfer(const toml::table& doc, const Address& from, const Address& to, bool replace, toml::table* output = nullptr)
		{
			const auto* source = Find(doc, from);
			if (!source || from.empty() || from == to || to.empty())
				return {};
			const auto* destination = Find(doc, to);
			Counts counts;
			for (const auto& field : Fields()) {
				const auto key = field.key;
				const auto* node = source->get(key);
				const bool paused = Paused(source, key);
				if (!node && !paused)
					continue;
				if (Continuous(to) && !Numeric(field.defaultValue)) {
					++counts.incompatible;
					continue;
				}
				if (destination && (destination->contains(key) || Paused(destination, key))) {
					++counts.conflicts;
					if (!replace)
						continue;
				}
				++counts.copied;
				if (!output)
					continue;
				const auto seconds = !Continuous(to) && to.front() != "interior" ?
				                         (*source)["entryTransitions"][key].value<float>() :
				                         std::optional<float>{};
				if (node) {
					const auto parsed = field.read(*node);
					if (!parsed)
						throw std::runtime_error(parsed.error());
					Set(*output, key, &*parsed, seconds);
				} else
					Set(*output, key, nullptr, {});
				SetPaused(*output, key, paused);
			}
			return counts;
		}

		using Targets = std::set<Address>;

		static void AddPeriods(Targets& targets, const Address& scene, const Address& source)
		{
			if (scene.empty() || scene.front() == "interior")
				return;
			auto target = scene;
			target.resize(scene.front() == "time" ? 1 : 2);
			for (const auto name : SceneLayers::names) {
				target.emplace_back(name);
				if (target != source)
					targets.insert(target);
				target.pop_back();
			}
		}

		static Counts Preview(const toml::table& doc, const Address& from, const Targets& targets, bool replace)
		{
			Counts total;
			for (const auto& to : targets) {
				const auto counts = Transfer(doc, from, to, replace);
				total.copied += counts.copied;
				total.conflicts += counts.conflicts;
				total.incompatible += counts.incompatible;
			}
			return total;
		}

		static void CopyBatch(const std::filesystem::path& directory, const toml::table& original,
			const Address& from, const Targets& targets, bool replace)
		{
			// Read every source and conflict from the same snapshot, even when two addresses share a parent.
			auto doc = original;
			unsigned copied = 0;
			for (const auto& to : targets) {
				if (to.empty() || to == from)
					continue;
				UpdateTable(doc, to, [&](toml::table& table) {
					copied += Transfer(original, from, to, replace, &table).copied;
				});
			}
			if (!copied)
				throw std::runtime_error("No compatible settings to copy.");
			Commit(directory, original, doc);
		}

		static void Save(const std::filesystem::path& directory, const toml::table& original,
			const Address& address, std::string_view key, const settings::Value* value, std::optional<float> seconds)
		{
			Edit(directory, original, address, [&](toml::table& table) {
				Set(table, key, value, seconds);
				SetPaused(table, key, false);
			});
		}

	private:
		static void SetPaused(toml::table& table, std::string_view key, bool pause)
		{
			if (pause && !table.contains("paused"))
				table.insert("paused", toml::table{});
			if (auto* entries = table["paused"].as_table()) {
				if (pause)
					entries->insert_or_assign(key, true);
				else
					entries->erase(key);
				if (entries->empty())
					table.erase("paused");
			}
		}

		static void Set(toml::table& table, std::string_view key, const settings::Value* value, std::optional<float> seconds)
		{
			if (value) {
				const auto& fields = Fields();
				const auto field = std::ranges::find(fields, key, &settings::FieldView::key);
				if (field == fields.end())
					throw std::runtime_error("Unknown scene setting.");
				settings::WriteValue(table, key, *value);
				// The general loader clamps values from older files. Do not save a new value
				// that would change on the next read.
				const auto parsed = field->read(*table.get(key));
				if (!parsed)
					throw std::runtime_error(parsed.error());
				if (*parsed != *value)
					throw std::runtime_error(std::format("Value outside the range for {}.", key));
			} else
				table.erase(key);
			if (value && seconds && !table.contains("entryTransitions"))
				table.insert("entryTransitions", toml::table{});
			if (auto* times = table["entryTransitions"].as_table()) {
				if (value && seconds)
					times->insert_or_assign(key, double(*seconds));
				else
					times->erase(key);
				if (times->empty())
					table.erase("entryTransitions");
			}
		}

		template <class Update>
		static void Edit(const std::filesystem::path& directory, const toml::table& original, const Address& address, Update update)
		{
			auto doc = original;
			UpdateTable(doc, address, update);
			Commit(directory, original, doc);
		}

		template <class Update>
		static void UpdateTable(toml::table& doc, const Address& address, Update update)
		{
			if (address.empty())
				throw std::runtime_error("Select a scene.");
			std::vector<toml::table*> parents{ &doc };
			for (const auto& part : address) {
				auto* parent = parents.back();
				if (!parent->contains(part))
					parent->insert(part, toml::table{});
				auto* child = (*parent)[part].as_table();
				if (!child)
					throw std::runtime_error("Expected a scene table.");
				parents.push_back(child);
			}
			update(*parents.back());
			for (std::size_t i = address.size(); i && parents[i]->empty(); --i)
				parents[i - 1]->erase(address[i - 1]);
		}

		static void Commit(const std::filesystem::path& directory, const toml::table& original, const toml::table& doc)
		{
			// Validate the whole candidate before writing, including period and duration rules.
			const SceneLayers checked{ doc };
			if (Read(directory) != original)
				throw std::runtime_error("Editor.toml changed on disk. Refresh the scene before saving.");
			std::filesystem::create_directories(directory);
			const auto temp = directory / "Editor.toml.tmp";
			std::ofstream out(temp, std::ios::binary | std::ios::noreplace);
			if (!out)
				throw std::runtime_error("Cannot create Editor.toml.tmp. Check the folder and any previous write.");
			try {
				out << doc;
				out.close();
				if (!out || toml::parse_file(temp.string()) != doc)
					throw std::runtime_error("Could not verify the new scene settings.");
				std::filesystem::rename(temp, directory / "Editor.toml");
			} catch (...) {
				std::error_code ec;
				std::filesystem::remove(temp, ec);
				throw;
			}
		}
	};
}
