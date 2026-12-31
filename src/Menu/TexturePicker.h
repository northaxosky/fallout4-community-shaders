#pragma once

#include "Menu/SettingField.h"

#include "RE/N/NiPointer.h"
#include "RE/N/NiTexture.h"

#include <DearModdingUI/Client.h>

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace cs::ui
{
	// Picks a texture by its path under Data. One per page; main thread only.
	class TexturePicker
	{
	public:
		// For a field body: a path box and a Browse button; keeps the path as typed.
		// a_id is unique on the page.
		Edit DrawPath(const std::string& a_id, std::string& a_path);

	private:
		struct Preview
		{
			std::string path;
			RE::NiPointer<RE::NiTexture> texture;
			dmui::Image image;
		};

		// The path picked this frame, if any.
		std::optional<std::string> DrawList();
		void Enter(std::string a_folder);
		void DrawPreview(const std::string& a_path);

		std::unordered_map<std::string, dmui::TextInputValue> _texts;
		// The path box in use, which keeps its unfinished text.
		std::string _typing;
		// The field whose file list is open.
		std::string _owner;

		std::string _folder;
		dmui::TextInputValue _search;
		std::vector<std::string> _folders;
		std::vector<std::string> _files;
		Preview _preview;
	};
}
