#pragma once

#include "Menu/SettingField.h"

#include "RE/N/NiPointer.h"
#include "RE/N/NiTexture.h"

#include <DearModdingUI/Client.h>

#include <optional>
#include <string>
#include <vector>

namespace cs::ui
{
	// Picks a texture by its path under Data. One per page; main thread only.
	class TexturePicker
	{
	public:
		// For a field body: a path box and a Browse button; keeps the path as typed.
		EditResult DrawPath(const std::string& a_label, std::string& a_path);
		// The open file list; once per frame after the fields.
		void DrawList();

	private:
		struct Preview
		{
			std::string path;
			RE::NiPointer<RE::NiTexture> texture;
			dmui::ImageResource image;
		};

		void Enter(std::string a_folder);
		void DrawPreview(const std::string& a_path);

		// The path box in use, and its unfinished text.
		std::string _typing;
		std::string _text;
		// The field that opened the list, and the file picked for it.
		std::string _owner;
		std::optional<std::string> _picked;

		bool _opening = false;
		std::string _folder;
		std::string _search;
		std::vector<std::string> _folders;
		std::vector<std::string> _files;
		Preview _preview;
	};
}
