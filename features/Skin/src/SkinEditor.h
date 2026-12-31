#pragma once

#include "SkinLibrary.h"

#include <string>

namespace cs::features::skin
{
	class SkinSurfaces;

	// Edits the material files of the skin seen this session.
	class SkinEditor
	{
	public:
		void Draw(SkinLibrary& a_library, SkinSurfaces& a_surfaces, const Settings& a_common);

	private:
		RecordId _selected = 0;
		std::string _search;
	};
}
