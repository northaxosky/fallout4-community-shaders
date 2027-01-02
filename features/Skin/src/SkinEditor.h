#pragma once

#include "Host/WorldView.h"
#include "Menu/EditSession.h"
#include "Menu/SearchList.h"
#include "Menu/TexturePicker.h"
#include "SkinLibrary.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace cs::features::skin
{
	class SkinSurfaces;

	// The Skin page of the CS Editor.
	class SkinEditor
	{
	public:
		SkinEditor(SkinLibrary& a_library, SkinSurfaces& a_surfaces, const Settings& a_common) :
			_library(a_library), _surfaces(a_surfaces), _common(a_common) {}

		void Draw(const std::optional<host::WorldView>& a_view, ui::EditSession& a_edits);

	private:
		// Where a value is set; a later layer wins.
		enum class Layer : std::size_t
		{
			kTexture,
			kPerson,
			kPersonTexture,
			kCount
		};
		static constexpr auto kLayerCount = static_cast<std::size_t>(Layer::kCount);
		using Layers = std::array<Material, kLayerCount>;

		void DrawFiles();
		// The skin textures of the picked person.
		std::vector<std::string> DrawPerson(const std::optional<host::WorldView>& a_view);
		void DrawTextures(const std::vector<std::string>& a_files);
		void DrawLayer();
		void DrawValues(ui::EditSession& a_edits);
		ui::Edit DrawParameter(std::size_t a_index, const Layers& a_layers, const Material& a_below, Material& a_material);
		ui::Edit DrawTexture(std::size_t a_index, const Layers& a_layers, const Material& a_below, Material& a_material);
		ui::Edit DrawCopy(Material& a_material);
		// Every file that sets a number; fills _copySources.
		std::vector<ui::ListRow> ListSources();

		[[nodiscard]] Layers GetLayers(const std::string& a_file) const;
		[[nodiscard]] std::string LayerName(std::size_t a_layer) const;
		// Says which layer sets a value; a_has tells whether one does.
		[[nodiscard]] std::string SourceOf(const std::array<bool, kLayerCount>& a_has, std::string_view a_unset) const;
		void Update(ui::Edit a_edit, const Material& a_material, ui::EditSession& a_edits);

		SkinLibrary& _library;
		SkinSurfaces& _surfaces;
		const Settings& _common;
		ui::TexturePicker _picker;
		RE::TESFormID _person = 0;
		std::string _personName;
		// Empty when a character file cannot name the person.
		std::string _target;
		std::string _file;
		Layer _layer = Layer::kTexture;
		// What the open list of DrawCopy offers.
		std::vector<Material> _copySources;
	};
}
