#pragma once

#include "Materials/RecordTable.h"
#include "Render/SharedFeatureData.h"
#include "SkinCharacters.h"
#include "SkinMaterial.h"

#include "RE/N/NiPointer.h"
#include "RE/N/NiTexture.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace cs::features::skin
{
	using materials::RecordId;
	using MaterialRegistry = materials::MaterialRegistry<Material>;
	using MaterialRecord = MaterialRegistry::Record;
	using TexturePaths = decltype(Material::textures);
	using MaterialRows = materials::RecordTable<Material, render::SkinData>;

	struct MaterialTextures
	{
		TexturePaths paths;
		std::array<RE::NiPointer<RE::NiTexture>, kTextureCount> loaded;
	};

	// What a draw shows: its record, 0 for the common settings, and its textures.
	struct SurfaceMaterial
	{
		RecordId id = 0;
		std::shared_ptr<const MaterialTextures> textures;
	};

	// The material files beside skin textures. Main thread, rows included.
	class SkinLibrary
	{
	public:
		explicit SkinLibrary(std::function<render::SkinData(const Settings&)> a_pack, const Settings& a_common);

		// The record of a MaterialFileName, 0 without a usable file; reads each once.
		[[nodiscard]] RecordId Find(const std::string& a_name);
		// The record of the same file under a character's layers.
		[[nodiscard]] RecordId Compose(const std::string& a_name, RecordId a_file, const Character& a_character);
		// Loads the record's textures, which live as long as a surface shows them.
		[[nodiscard]] SurfaceMaterial Show(RecordId a_id);
		// Drops unsaved edits; every file is read again when it is next shown.
		void Reload();

		// A file's material, unsaved edits included; empty without a usable file.
		[[nodiscard]] Material Shown(const std::string& a_name);
		// As last read or written.
		[[nodiscard]] Material Saved(const std::string& a_name);
		void Preview(const std::string& a_name, Material a_material);
		// Writes the loose file and shows the material.
		[[nodiscard]] std::expected<void, std::string> Save(const std::string& a_name, const Material& a_material);
		[[nodiscard]] static std::string File(const std::string& a_name);

		// Whether a record is a file, and not a character's layers over one.
		[[nodiscard]] static bool IsFile(const MaterialRecord& a_record) { return !a_record.name.contains(kCharacterMark); }

		[[nodiscard]] const SkinCharacters& Characters() const noexcept { return _characters; }
		[[nodiscard]] SkinCharacters& Characters() noexcept { return _characters; }
		[[nodiscard]] const MaterialRegistry& Records() const noexcept { return _registry; }
		[[nodiscard]] std::size_t FileCount() const;
		[[nodiscard]] MaterialRows& Rows() noexcept { return _rows; }
		[[nodiscard]] std::size_t Rejected() const noexcept { return _rejected; }

	private:
		// No path holds this character.
		static constexpr char kCharacterMark = '|';

		[[nodiscard]] RecordId Load(const std::string& a_name);
		// The record of a file, now holding a_material; 0 when the table is full.
		[[nodiscard]] RecordId Publish(const std::string& a_name, Material a_material);

		MaterialRegistry _registry;
		MaterialRows _rows;
		// By file name; the entry of a missing or rejected file has no record.
		std::unordered_map<std::string, RecordId> _files;
		// By file name and target.
		std::unordered_map<std::string, RecordId> _composed;
		std::unordered_map<RecordId, std::weak_ptr<const MaterialTextures>> _textures;
		SkinCharacters _characters;
		std::size_t _rejected = 0;
	};
}
