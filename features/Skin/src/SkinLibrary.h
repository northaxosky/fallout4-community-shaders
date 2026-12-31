#pragma once

#include "Materials/RecordTable.h"
#include "Render/SharedFeatureData.h"
#include "SkinCharacters.h"
#include "SkinMaterial.h"

#include "RE/N/NiPointer.h"
#include "RE/N/NiTexture.h"

#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace cs::features::skin
{
	using materials::RecordId;
	using MaterialRegistry = materials::MaterialRegistry<Material>;
	using MaterialRecord = MaterialRegistry::Record;
	using MaterialTextures = std::array<RE::NiPointer<RE::NiTexture>, kTextureCount>;
	using MaterialRows = materials::RecordTable<Material, render::SkinData>;

	// What a draw shows: its record, 0 for the common settings, and its textures.
	struct SurfaceMaterial
	{
		RecordId id = 0;
		MaterialTextures textures;
	};

	// The material files beside skin textures. Main thread, rows included.
	class SkinLibrary
	{
	public:
		explicit SkinLibrary(std::function<render::SkinData(const Settings&)> a_pack, const Settings& a_common);

		// The usable material file of a MaterialFileName; reads each once.
		[[nodiscard]] SurfaceMaterial Find(const std::string& a_name);
		// The same material under a character's layers.
		[[nodiscard]] SurfaceMaterial Compose(const std::string& a_name, const SurfaceMaterial& a_file, const Character& a_character);
		// Drops unsaved edits; every file is read again when it is next shown.
		void Reload();
		// Writes the loose file and publishes the material.
		[[nodiscard]] std::expected<void, std::string> Save(const MaterialRecord& a_record, const Material& a_material);

		// Whether a record is a file, and not a character's layers over one.
		[[nodiscard]] static bool IsFile(const MaterialRecord& a_record) { return !a_record.name.contains(kCharacterMark); }

		[[nodiscard]] const SkinCharacters& Characters() const noexcept { return _characters; }
		[[nodiscard]] const MaterialRegistry& Records() const noexcept { return _registry; }
		[[nodiscard]] std::size_t FileCount() const;
		[[nodiscard]] MaterialRows& Rows() noexcept { return _rows; }
		[[nodiscard]] std::size_t Rejected() const noexcept { return _rejected; }

	private:
		// No path holds this character.
		static constexpr char kCharacterMark = '|';

		[[nodiscard]] SurfaceMaterial Load(const std::string& a_name);

		MaterialRegistry _registry;
		MaterialRows _rows;
		// By file name; the entry of a missing or rejected file has no record.
		std::unordered_map<std::string, SurfaceMaterial> _files;
		// By file name and target.
		std::unordered_map<std::string, SurfaceMaterial> _composed;
		SkinCharacters _characters;
		std::size_t _rejected = 0;
	};
}
